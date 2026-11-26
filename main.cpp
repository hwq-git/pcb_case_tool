// ============================================================================
// PCB Case Tool - 3D 文件查看 + PCB 外壳参数化建模
// 依赖: GLFW3, GLEW, OpenGL 3.3 Core (Mesa 兼容)
// 复用自 blackhole_simulation 的 Vec3/Mat4/轨道相机
//
// 操作:
//   左键拖拽   旋转视角
//   右键拖拽   平移视角
//   滚轮       缩放
//   F5         重载 config.ini 并重建外壳
//   O          打开 STL/OBJ 文件（也可直接拖放文件到窗口）
//   S          导出当前外壳为 STL
//   W          线框/实体切换
//   B          显示/隐藏 PCB 板
//   K          显示/隐藏元件占位盒
//   G          显示/隐藏地面网格
//   R          重置相机
//   H          打印帮助
// ============================================================================
#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include "math3d.h"
#include "mesh.h"
#include "case_builder.h"

#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

// ---------------- 着色器 ----------------
static const char* OBJ_VS = R"glsl(
#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNor;
uniform mat4 uVP;
uniform mat4 uModel;
out vec3 vNor;
out vec3 vWorld;
void main() {
    vNor = mat3(uModel) * aNor;
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorld = wp.xyz;
    gl_Position = uVP * wp;
}
)glsl";

static const char* OBJ_FS = R"glsl(
#version 330 core
in vec3 vNor;
in vec3 vWorld;
uniform vec3 uColor;
uniform vec3 uCamPos;
uniform float uOpacity;
out vec4 FragColor;
void main() {
    vec3 N = normalize(vNor);
    vec3 L = normalize(vec3(0.5, 0.9, 0.35));
    vec3 V = normalize(uCamPos - vWorld);
    vec3 H = normalize(L + V);
    float diff = max(dot(N, L), 0.0);
    float spec = pow(max(dot(N, H), 0.0), 32.0);
    // 半球环境光：上方偏冷，下方偏暖
    float hemi = 0.5 + 0.5 * N.y;
    vec3 amb = mix(vec3(0.16,0.14,0.12), vec3(0.36,0.40,0.46), hemi);
    vec3 col = uColor * (amb + diff*0.85) + vec3(0.9,0.93,1.0)*spec*0.28;
    // 简单的轮廓补光，让暗面不死黑
    col += uColor * 0.10 * max(dot(N, normalize(vec3(-0.6,0.2,-0.7))),0.0);
    col = col / (1.0 + col*0.25);
    FragColor = vec4(pow(clamp(col,0.0,1.0), vec3(1.0/2.2)), uOpacity);
}
)glsl";

static GLuint compileShader(GLenum type, const char* src) {
    GLuint id=glCreateShader(type);
    glShaderSource(id,1,&src,nullptr);
    glCompileShader(id);
    GLint ok=0; glGetShaderiv(id,GL_COMPILE_STATUS,&ok);
    if (!ok) { char log[2048]; glGetShaderInfoLog(id,2048,nullptr,log);
               std::fprintf(stderr,"[Shader error]\n%s\n",log); }
    return id;
}
static GLuint makeProgram(const char* vs, const char* fs) {
    GLuint p=glCreateProgram();
    GLuint v=compileShader(GL_VERTEX_SHADER,vs);
    GLuint f=compileShader(GL_FRAGMENT_SHADER,fs);
    glAttachShader(p,v); glAttachShader(p,f); glLinkProgram(p);
    GLint ok=0; glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if (!ok) { char log[2048]; glGetProgramInfoLog(p,2048,nullptr,log);
               std::fprintf(stderr,"[Link error]\n%s\n",log); }
    glDeleteShader(v); glDeleteShader(f);
    return p;
}

// ---------------- 可渲染对象 ----------------
struct DrawObj {
    GLuint vao=0, vbo=0, ebo=0;
    size_t count=0;
    Vec3 color;
    bool visible=true;
    bool wireframe=false;
    std::string name;
};

static void uploadMesh(DrawObj& d, const Mesh& m, Vec3 color) {
    if (d.vao) { glDeleteVertexArrays(1,&d.vao); glDeleteBuffers(1,&d.vbo); glDeleteBuffers(1,&d.ebo); }
    d.vao=d.vbo=d.ebo=0; d.count=0; d.color=color;
    if (m.pos.empty()) return;
    // 交错缓冲: pos(3) + nor(3)
    std::vector<float> data;
    data.reserve(m.pos.size()*6);
    for (size_t i=0;i<m.pos.size();++i) {
        data.push_back(m.pos[i].x); data.push_back(m.pos[i].y); data.push_back(m.pos[i].z);
        data.push_back(m.nor[i].x); data.push_back(m.nor[i].y); data.push_back(m.nor[i].z);
    }
    glGenVertexArrays(1,&d.vao); glGenBuffers(1,&d.vbo); glGenBuffers(1,&d.ebo);
    glBindVertexArray(d.vao);
    glBindBuffer(GL_ARRAY_BUFFER,d.vbo);
    glBufferData(GL_ARRAY_BUFFER,data.size()*sizeof(float),data.data(),GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,24,(void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,24,(void*)12);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,d.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,m.idx.size()*sizeof(uint32_t),m.idx.data(),GL_STATIC_DRAW);
    d.count=m.idx.size();
    glBindVertexArray(0);
}

// ---------------- 全局状态 ----------------
static CaseConfig gCfg;
static Mesh gCaseMesh, gBoardMesh, gKeepoutMesh, gUserMesh;
static DrawObj gCaseObj, gBoardObj, gKeepoutObj, gUserObj, gGridObj;
static bool gShowBoard=true, gShowKeepout=false, gWireframe=false, gShowGrid=true;
static bool gUserLoaded=false;
static std::string gConfigPath="config.ini";
static std::string gPendingModel;  // 命令行传入的待加载模型
static std::string gStatus="就绪";

// 轨道相机
static float  gYaw=0.7f, gPitch=0.32f, gDist=90.0f;
static Vec3   gTarget(0,8,0);
static bool   gDragRotate=false, gDragPan=false;
static double gLastX=0,gLastY=0;

static void resetCamera() {
    // 查看导入模型时以模型为取景中心，否则仍对准默认外壳
    const Mesh& ref = gUserLoaded ? gUserMesh : gCaseMesh;
    Vec3 lo,hi; meshBounds(ref,lo,hi);
    gTarget=Vec3((lo.x+hi.x)*0.5f,(lo.y+hi.y)*0.5f,(lo.z+hi.z)*0.5f);
    float span=std::max(hi.x-lo.x,std::max(hi.y-lo.y,hi.z-lo.z));
    gDist=std::max(20.0f, span*2.0f);
    gYaw=0.7f; gPitch=0.32f;
}
static Vec3 cameraPos() {
    float cp=std::cos(gPitch);
    return Vec3(gTarget.x+gDist*cp*std::sin(gYaw),
                gTarget.y+gDist*std::sin(gPitch),
                gTarget.z+gDist*cp*std::cos(gYaw));
}

static void cursorCB(GLFWwindow*, double x, double y) {
    float dx=(float)(x-gLastX), dy=(float)(y-gLastY);
    if (gDragRotate) {
        gYaw += dx*0.008f;
        gPitch += dy*0.008f;
        if (gPitch>1.50f) gPitch=1.50f;
        if (gPitch<-1.50f) gPitch=-1.50f;
    } else if (gDragPan) {
        Vec3 cam=cameraPos();
        Vec3 f=normalize(gTarget-cam);
        Vec3 r=normalize(cross(f,Vec3(0,1,0)));
        Vec3 u=cross(r,f);
        float k=gDist*0.0015f;
        gTarget=gTarget + r*(-dx*k) + u*(dy*k);
    }
    gLastX=x; gLastY=y;
}
static void mouseCB(GLFWwindow* w,int button,int action,int) {
    if (button==GLFW_MOUSE_BUTTON_LEFT)  gDragRotate=(action==GLFW_PRESS);
    if (button==GLFW_MOUSE_BUTTON_RIGHT) gDragPan=(action==GLFW_PRESS);
    if (action==GLFW_PRESS) glfwGetCursorPos(w,&gLastX,&gLastY);
}
static void scrollCB(GLFWwindow*,double,double y) {
    gDist *= std::pow(0.88f,(float)y);
    if (gDist<5.0f) gDist=5.0f;
    if (gDist>500.0f) gDist=500.0f;
}

static void rebuildCase() {
    std::string err;
    if (!loadConfig(gConfigPath,gCfg,&err)) { gStatus="配置错误: "+err; std::fprintf(stderr,"%s\n",gStatus.c_str()); return; }
    gUserLoaded=false;   // F5 重建外壳时回到建模模式
    buildCase(gCfg,gCaseMesh);
    buildBoard(gCfg,gBoardMesh);
    buildComponentBox(gCfg,gKeepoutMesh);
    uploadMesh(gCaseObj,gCaseMesh,Vec3(0.68f,0.72f,0.78f));
    uploadMesh(gBoardObj,gBoardMesh,Vec3(0.12f,0.48f,0.24f));
    uploadMesh(gKeepoutObj,gKeepoutMesh,Vec3(0.95f,0.65f,0.15f));
    gStatus="外壳已重建: "+std::to_string(gCaseMesh.triCount())+" 三角形";
    std::printf("[OK] %s\n",gStatus.c_str());
}

static void openModelFile(const std::string& path) {
    std::string ext;
    size_t dot=path.find_last_of('.');
    if (dot!=std::string::npos) {
        ext=path.substr(dot+1);
        for (char& c:ext) c=(char)std::tolower((unsigned char)c);
    }
    Mesh m; std::string err; bool ok=false;
    if (ext=="stl") ok=loadSTL(path,m,&err);
    else if (ext=="obj") ok=loadOBJ(path,m,&err);
    else { gStatus="不支持的格式: "+ext; std::printf("[ERR] %s\n",gStatus.c_str()); return; }
    if (!ok) { gStatus="加载失败: "+err; std::printf("[ERR] %s\n",gStatus.c_str()); return; }
    size_t origTris=m.triCount();
    // 这台机器走软件渲染，超大网格会卡死；自动简化到可交互的数量
    const size_t MAX_TRIS=40000;
    if (origTris>MAX_TRIS) {
        std::printf("[提示] 模型 %zu 三角形过大，正在简化至约 %zu...\n",origTris,MAX_TRIS);
        m=simplifyMesh(m,MAX_TRIS);
        std::printf("[提示] 简化完成: %zu 三角形\n",m.triCount());
    }
    // 自动居中到原点上方
    Vec3 lo,hi; meshBounds(m,lo,hi);
    Vec3 c((lo.x+hi.x)*0.5f,(lo.y+hi.y)*0.5f,(lo.z+hi.z)*0.5f);
    m.translate(Vec3(-c.x,-lo.y,-c.z));
    gUserMesh=m;
    uploadMesh(gUserObj,gUserMesh,Vec3(0.35f,0.72f,0.92f));
    gUserLoaded=true;
    gStatus="已加载 "+path+" ("+std::to_string(origTris)+" → "+std::to_string(m.triCount())+" 三角形)";
    std::printf("[OK] %s\n",gStatus.c_str());
    resetCamera();
}

static void exportSTL() {
    if (gCaseMesh.idx.empty()) { gStatus="没有可导出的外壳"; return; }
    std::string path="case_output.stl";
    std::string err;
    if (saveSTL(path,gCaseMesh,&err)) {
        gStatus="已导出 "+path+" ("+std::to_string(gCaseMesh.triCount())+" 三角形)";
        std::printf("[OK] %s\n",gStatus.c_str());
    } else { gStatus="导出失败: "+err; std::printf("[ERR] %s\n",gStatus.c_str()); }
}

static void dropCB(GLFWwindow*, int count, const char** paths) {
    if (count>0) openModelFile(paths[0]);
}

static void help() {
    std::printf(
        "\n===== PCB Case Tool =====\n"
        " 左键拖拽   旋转视角\n"
        " 右键拖拽   平移视角\n"
        " 滚轮       缩放\n"
        " F5         重载 config.ini\n"
        " O          打开 STL/OBJ（或直接拖放文件到窗口）\n"
        " S          导出外壳为 case_output.stl\n"
        " W          线框/实体切换\n"
        " B          显示/隐藏 PCB 板\n"
        " K          显示/隐藏元件占位盒\n"
        " G          显示/隐藏网格\n"
        " R          重置相机\n"
        " H          本帮助\n"
        "========================\n\n");
}

static void keyCB(GLFWwindow*,int key,int,int action,int) {
    if (action!=GLFW_PRESS) return;
    switch (key) {
        case GLFW_KEY_F5: rebuildCase(); break;
        case GLFW_KEY_S:  exportSTL(); break;
        case GLFW_KEY_W:  gWireframe=!gWireframe; break;
        case GLFW_KEY_B:  gShowBoard=!gShowBoard; break;
        case GLFW_KEY_K:  gShowKeepout=!gShowKeepout; break;
        case GLFW_KEY_G:  gShowGrid=!gShowGrid; break;
        case GLFW_KEY_R:  resetCamera(); break;
        case GLFW_KEY_H:  help(); break;
        case GLFW_KEY_O:  std::printf("[提示] 直接把 STL/OBJ 文件拖进窗口即可打开\n"); break;
    }
}

static void buildGrid(DrawObj& g) {
    Mesh m;
    const float S=200.0f, step=10.0f;
    for (float i=-S;i<=S;i+=step) {
        float z=i;
        m.pos.push_back(Vec3(-S,0,z)); m.nor.push_back(Vec3(0,1,0));
        m.pos.push_back(Vec3( S,0,z)); m.nor.push_back(Vec3(0,1,0));
        m.pos.push_back(Vec3(z,0,-S)); m.nor.push_back(Vec3(0,1,0));
        m.pos.push_back(Vec3(z,0, S)); m.nor.push_back(Vec3(0,1,0));
    }
    uploadMesh(g,m,Vec3(0.30f,0.30f,0.32f));
    // 网格用 LINES 绘制：直接按顶点数画（每 2 个顶点一条线）
    g.count=m.pos.size();
}

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);   // 中文状态信息在 Windows 控制台不再乱码
#endif
    std::printf("PCB Case Tool 启动中...\n");
    help();

    if (!glfwInit()) { std::fprintf(stderr,"GLFW 初始化失败\n"); return 1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);
    glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);

    GLFWwindow* window=glfwCreateWindow(1100,720,"PCB Case Tool - 3D查看 + 外壳建模",nullptr,nullptr);
    if (!window) { std::fprintf(stderr,"窗口创建失败\n"); glfwTerminate(); return 1; }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    glewExperimental=GL_TRUE;
    if (glewInit()!=GLEW_OK) { std::fprintf(stderr,"GLEW 初始化失败\n"); return 1; }

    glfwSetCursorPosCallback(window,cursorCB);
    glfwSetMouseButtonCallback(window,mouseCB);
    glfwSetScrollCallback(window,scrollCB);
    glfwSetKeyCallback(window,keyCB);
    glfwSetDropCallback(window,dropCB);

    GLuint prog=makeProgram(OBJ_VS,OBJ_FS);
    GLint uVP=glGetUniformLocation(prog,"uVP");
    GLint uModel=glGetUniformLocation(prog,"uModel");
    GLint uColor=glGetUniformLocation(prog,"uColor");
    GLint uCamPos=glGetUniformLocation(prog,"uCamPos");

    // 命令行参数：配置文件 或 模型文件
    if (argc>1) {
        std::string a=argv[1];
        size_t dot=a.find_last_of('.');
        std::string ext=(dot==std::string::npos)?"":a.substr(dot+1);
        if (ext=="ini") gConfigPath=a;
        else if (ext=="stl" || ext=="obj") gPendingModel=a;  // 启动后加载模型
    }
    rebuildCase();
    buildGrid(gGridObj);
    if (!gPendingModel.empty()) openModelFile(gPendingModel);
    else resetCamera();

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glClearColor(0.09f,0.10f,0.12f,1.0f);

    Mat4 identity;
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        int w,h; glfwGetFramebufferSize(window,&w,&h);
        glViewport(0,0,w,h);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);

        Vec3 cam=cameraPos();
        Mat4 view=Mat4::lookAt(cam,gTarget,Vec3(0,1,0));
        Mat4 proj=Mat4::perspective(0.85f,(float)w/(float)h,0.1f,2000.0f);
        Mat4 vp=proj*view;

        glUseProgram(prog);
        glUniformMatrix4fv(uVP,1,GL_FALSE,(float*)&vp.m);
        glUniformMatrix4fv(uModel,1,GL_FALSE,(float*)&identity.m);
        glUniform3f(uCamPos,cam.x,cam.y,cam.z);

        if (gWireframe) glPolygonMode(GL_FRONT_AND_BACK,GL_LINE);

        // 网格（LINES 模式单独画）
        if (gShowGrid && !gWireframe) {
            glUniform3f(uColor,0.30f,0.30f,0.32f);
            glBindVertexArray(gGridObj.vao);
            glDrawArrays(GL_LINES,0,(GLsizei)gGridObj.count);
        }

        auto drawObj=[&](DrawObj& d){
            if (!d.visible || d.count==0) return;
            glUniform3f(uColor,d.color.x,d.color.y,d.color.z);
            glBindVertexArray(d.vao);
            glDrawElements(GL_TRIANGLES,(GLsizei)d.count,GL_UNSIGNED_INT,nullptr);
        };
        if (gUserLoaded) {
            drawObj(gUserObj);          // 查看模式：只显示导入的模型，避免与外壳叠加
        } else {
            drawObj(gCaseObj);
            if (gShowBoard) drawObj(gBoardObj);
            if (gShowKeepout) drawObj(gKeepoutObj);
        }

        glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
        glBindVertexArray(0);
        glfwSwapBuffers(window);
    }

    glfwTerminate();
    return 0;
}
