// ============================================================================
// PCB Case Tool - 3D 文件查看 + PCB 外壳参数化建模
// 依赖: GLFW3, GLEW, OpenGL 3.3 Core (Mesa 兼容)
// 复用自 blackhole_simulation 的 Vec3/Mat4/轨道相机
//
// 操作:
//   左键拖拽 旋转 / 右键拖拽 平移 / 滚轮 缩放
//   F5       重载配置并重建外壳（回到建模模式）
//   O        打开 STL/OBJ（可多选）；也可直接拖放一个或多个文件到窗口
//   [ ]      多文件查看时切换上一个 / 下一个；A 显示全部
//   S / E    快速导出 STL / OBJ（查看模式导出未简化的导入模型）
//   Shift+S / Shift+E  分件导出底盒 + 顶盖
//   Ctrl+S   另存为：自选文件名与 STL/OBJ 格式
//   C 颜色开关 / W 线框 / B PCB板 / K 占位盒 / G 网格 / R 重置相机 / H 窗口内帮助
// ============================================================================
#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include "math3d.h"
#include "mesh.h"
#include "case_builder.h"
#include "hud.h"
#include "file_dialog.h"

#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cctype>
#include <algorithm>
#include <utility>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

// ---------------- 着色器 ----------------
static const char* OBJ_VS = R"glsl(
#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNor;
layout(location=2) in vec3 aCol;
uniform mat4 uVP;
uniform mat4 uModel;
out vec3 vNor;
out vec3 vWorld;
out vec3 vCol;
void main() {
    vNor = mat3(uModel) * aNor;
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorld = wp.xyz;
    vCol = aCol;
    gl_Position = uVP * wp;
}
)glsl";

static const char* OBJ_FS = R"glsl(
#version 330 core
in vec3 vNor;
in vec3 vWorld;
in vec3 vCol;
uniform vec3 uColor;
uniform vec3 uCamPos;
uniform float uOpacity;
uniform int uUseVertexColor;
out vec4 FragColor;
void main() {
    vec3 base = (uUseVertexColor == 1) ? vCol : uColor;
    vec3 N = normalize(vNor);
    vec3 L = normalize(vec3(0.5, 0.9, 0.35));
    vec3 V = normalize(uCamPos - vWorld);
    vec3 H = normalize(L + V);
    float diff = max(dot(N, L), 0.0);
    float spec = pow(max(dot(N, H), 0.0), 32.0);
    float hemi = 0.5 + 0.5 * N.y;
    vec3 amb = mix(vec3(0.16,0.14,0.12), vec3(0.36,0.40,0.46), hemi);
    vec3 col = base * (amb + diff*0.85) + vec3(0.9,0.93,1.0)*spec*0.28;
    col += base * 0.10 * max(dot(N, normalize(vec3(-0.6,0.2,-0.7))),0.0);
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
    bool hasColor=false;       // 网格自带逐顶点颜色
    bool visible=true;
    bool wireframe=false;
    std::string name;
};

static void uploadMesh(DrawObj& d, const Mesh& m, Vec3 color) {
    if (d.vao) { glDeleteVertexArrays(1,&d.vao); glDeleteBuffers(1,&d.vbo); glDeleteBuffers(1,&d.ebo); }
    d.vao=d.vbo=d.ebo=0; d.count=0; d.color=color; d.hasColor=m.hasColors();
    if (m.pos.empty()) return;
    std::vector<float> data;
    data.reserve(m.pos.size()*9);
    for (size_t i=0;i<m.pos.size();++i) {
        data.push_back(m.pos[i].x); data.push_back(m.pos[i].y); data.push_back(m.pos[i].z);
        data.push_back(m.nor[i].x); data.push_back(m.nor[i].y); data.push_back(m.nor[i].z);
        Vec3 c=d.hasColor ? m.col[i] : Vec3(1,1,1);
        data.push_back(c.x);    data.push_back(c.y);    data.push_back(c.z);
    }
    glGenVertexArrays(1,&d.vao); glGenBuffers(1,&d.vbo); glGenBuffers(1,&d.ebo);
    glBindVertexArray(d.vao);
    glBindBuffer(GL_ARRAY_BUFFER,d.vbo);
    glBufferData(GL_ARRAY_BUFFER,data.size()*sizeof(float),data.data(),GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,36,(void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,36,(void*)12);
    glEnableVertexAttribArray(2); glVertexAttribPointer(2,3,GL_FLOAT,GL_FALSE,36,(void*)24);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,d.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,m.idx.size()*sizeof(uint32_t),m.idx.data(),GL_STATIC_DRAW);
    d.count=m.idx.size();
    glBindVertexArray(0);
}

// ---------------- 全局状态 ----------------
struct LoadedModel {
    std::string path, baseName;
    Mesh display;        // 显示用（可能简化），已居中/排布
    Mesh full;           // 导出用（未简化），仅 simplified=true 时存在
    size_t origTris=0;
    bool simplified=false;
    float halfW=0;
};

static CaseConfig gCfg;
static Mesh gCaseMesh, gBoardMesh, gKeepoutMesh, gUserMesh;
static DrawObj gCaseObj, gBoardObj, gKeepoutObj, gUserObj, gGridObj;
static bool gShowBoard=true, gShowKeepout=false, gWireframe=false, gShowGrid=true;
static bool gUseVertexColor=true;          // C 键切换：优先用 OBJ 顶点色 / MTL 材质色
static bool gUserLoaded=false;
static std::string gConfigPath="config.ini";
static std::vector<std::string> gPendingModels;
static std::vector<LoadedModel> gModels;
static int gActiveModel=-1;                 // -1 = 全部显示
static Hud gHud;
static const size_t MAX_TRIS=40000;

// 轨道相机
static float  gYaw=0.7f, gPitch=0.32f, gDist=90.0f;
static Vec3   gTarget(0,8,0);
static bool   gDragRotate=false, gDragPan=false;
static double gLastX=0,gLastY=0;

static std::string baseName(const std::string& p) {
    size_t s=p.find_last_of("\\/");
    return s==std::string::npos ? p : p.substr(s+1);
}
static std::string lowerExt(const std::string& p) {
    size_t dot=p.find_last_of('.');
    std::string e=(dot==std::string::npos)?"":p.substr(dot+1);
    for(char& c:e) c=(char)std::tolower((unsigned char)c);
    return e;
}

static void setStatus(const std::string& s, MsgKind k=MsgKind::Info) {
    const char* pre="[..] ";
    if(k==MsgKind::Ok) pre="[OK] ";
    else if(k==MsgKind::Warn) pre="[!!] ";
    else if(k==MsgKind::Err) pre="[XX] ";
    gHud.addMessage(s,k);
    std::printf("%s%s\n",pre,s.c_str());
    std::fflush(stdout);
}

static void updateInfo() {
    std::string s="PCB Case Tool  |  ";
    if (gUserLoaded) {
        s += "查看模式  |  ";
        if (gActiveModel<0) s += "全部 "+std::to_string(gModels.size())+" 个模型";
        else s += "模型 "+std::to_string(gActiveModel+1)+"/"+std::to_string(gModels.size())
                + ": "+gModels[gActiveModel].baseName;
        s += "  |  显示 "+std::to_string(gUserMesh.triCount())+" 三角形";
    } else {
        s += "建模模式  |  配置 "+baseName(gConfigPath)+"  |  shape="+gCfg.shape
           + "  |  "+std::to_string(gCaseMesh.triCount())+" 三角形";
    }
    gHud.setInfo(s);
    gHud.setHint("F5 重建    S/E 导出    C 颜色    Ctrl+S 另存为    H 帮助");
}

static void resetCamera() {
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
    if (!loadConfig(gConfigPath,gCfg,&err)) {
        setStatus("配置错误: "+err,MsgKind::Err); return;
    }
    gModels.clear(); gActiveModel=-1; gUserLoaded=false;   // F5 回到建模模式
    buildCase(gCfg,gCaseMesh);
    buildBoard(gCfg,gBoardMesh);
    buildComponentBox(gCfg,gKeepoutMesh);
    uploadMesh(gCaseObj,gCaseMesh,gCfg.caseColor);
    uploadMesh(gBoardObj,gBoardMesh,gCfg.boardColor);
    uploadMesh(gKeepoutObj,gKeepoutMesh,gCfg.keepoutColor);
    setStatus("外壳已重建: "+std::to_string(gCaseMesh.triCount())+" 三角形",MsgKind::Ok);
    updateInfo();
}

// 按当前显示范围合并显示网格
static void refreshUserView(bool resetCam) {
    gUserMesh.clear();
    if (gActiveModel<0) {
        for (const LoadedModel& m : gModels) mergeMesh(gUserMesh,m.display);
    } else if (gActiveModel<(int)gModels.size()) {
        mergeMesh(gUserMesh,gModels[gActiveModel].display);
    }
    gUserMesh.name="UserModel";
    uploadMesh(gUserObj,gUserMesh,gCfg.modelColor);
    gUserLoaded=!gModels.empty();
    if (resetCam) resetCamera();
    updateInfo();
}

// 按当前显示范围合并导出网格（用未简化的原始几何）
static Mesh collectExportMesh() {
    Mesh out;
    if (!gUserLoaded) { out=gCaseMesh; return out; }
    auto add=[&](const LoadedModel& m){ mergeMesh(out, m.simplified ? m.full : m.display); };
    if (gActiveModel<0) { for (const LoadedModel& m : gModels) add(m); }
    else if (gActiveModel<(int)gModels.size()) add(gModels[gActiveModel]);
    out.name="Imported";
    return out;
}

static bool loadByExt(const std::string& path, Mesh& m, std::string& err) {
    std::string ext=lowerExt(path);
    if (ext=="stl") return loadSTL(path,m,&err);
    if (ext=="obj") return loadOBJ(path,m,&err);
    err="不支持的格式: "+(ext.empty()?"(无扩展名)" : ext);
    return false;
}

static void openModelFiles(const std::vector<std::string>& paths) {
    std::vector<LoadedModel> loaded;
    size_t totalOrig=0, totalShown=0;
    int simplifiedCount=0, coloredCount=0, failed=0;
    for (const std::string& path : paths) {
        Mesh m; std::string err;
        if (!loadByExt(path,m,err)) {
            setStatus("加载失败: "+baseName(path)+" - "+err,MsgKind::Err); ++failed; continue;
        }
        if (m.hasColors()) ++coloredCount;
        size_t orig=m.triCount();
        // 居中：XZ 对齐中心，底面贴 y=0
        Vec3 lo,hi; meshBounds(m,lo,hi);
        Vec3 c((lo.x+hi.x)*0.5f,(lo.y+hi.y)*0.5f,(lo.z+hi.z)*0.5f);
        m.translate(Vec3(-c.x,-lo.y,-c.z));
        float w=hi.x-lo.x;

        LoadedModel lm;
        lm.path=path; lm.baseName=baseName(path); lm.origTris=orig; lm.halfW=w*0.5f;
        if (orig>MAX_TRIS) {
            lm.simplified=true;
            lm.full=m;                       // 完整网格留给导出，不写回原文件
            lm.display=simplifyMesh(m,MAX_TRIS);
            ++simplifiedCount;
        } else lm.display=m;
        totalOrig+=orig; totalShown+=lm.display.triCount();
        loaded.push_back(std::move(lm));
    }
    if (loaded.empty()) { setStatus("没有成功加载任何模型",MsgKind::Err); return; }

    // 多个模型沿 X 并排摆放，避免叠在一起（display 与 full 施加同样的位移）
    if (loaded.size()>1) {
        float maxW=0, totalW=0;
        for (const LoadedModel& m : loaded) { maxW=std::max(maxW,m.halfW*2.0f); totalW+=m.halfW*2.0f; }
        float gap=maxW*0.15f+1.0f;
        float cursor=-(totalW+gap*(float)(loaded.size()-1))*0.5f;
        for (LoadedModel& m : loaded) {
            Vec3 lo,hi; meshBounds(m.display,lo,hi);
            float dx=cursor-lo.x;
            m.display.translate(Vec3(dx,0,0));
            if (m.simplified) m.full.translate(Vec3(dx,0,0));
            cursor += (hi.x-lo.x)+gap;
        }
    }

    gModels=std::move(loaded);
    gActiveModel=-1;
    refreshUserView(true);
    std::string msg="已加载 "+std::to_string(gModels.size())+" 个文件，"
                  + std::to_string(totalOrig)+" → "+std::to_string(totalShown)+" 三角形";
    if (simplifiedCount>0) msg += "（"+std::to_string(simplifiedCount)+" 个已简化显示，导出仍用原始网格）";
    if (coloredCount>0) msg += "；"+std::to_string(coloredCount)+" 个含颜色（按 C 切换）";
    if (failed>0) msg += "；"+std::to_string(failed)+" 个失败";
    setStatus(msg,MsgKind::Ok);
}

static void switchModel(int delta) {
    if (gModels.empty()) { setStatus("当前没有已加载的模型",MsgKind::Warn); return; }
    int n=(int)gModels.size();
    if (gActiveModel<0) gActiveModel = delta>0 ? 0 : n-1;
    else gActiveModel = (gActiveModel+delta+n)%n;
    refreshUserView(true);
    setStatus("查看 "+std::to_string(gActiveModel+1)+"/"+std::to_string(n)
              +": "+gModels[gActiveModel].baseName
              +" ("+std::to_string(gModels[gActiveModel].origTris)+" 三角形)",MsgKind::Info);
}

static void showAllModels() {
    if (gModels.empty()) { setStatus("当前没有已加载的模型",MsgKind::Warn); return; }
    gActiveModel=-1;
    refreshUserView(true);
    setStatus("显示全部 "+std::to_string(gModels.size())+" 个模型",MsgKind::Info);
}

static void exportTo(const std::string& path, const Mesh& m, const std::string& note="") {
    std::string err;
    if (m.triCount()==0) { setStatus("没有可导出的几何",MsgKind::Err); return; }
    if (saveMeshAuto(path,m,&err))
        setStatus("已导出 "+path+" ("+std::to_string(m.triCount())+" 三角形"+note+")",MsgKind::Ok);
    else setStatus("导出失败: "+err,MsgKind::Err);
}

static void quickExport(const std::string& ext) {
    if (gUserLoaded) {
        Mesh m=collectExportMesh();
        exportTo("model_export."+ext,m,"，未简化的原始网格");
    } else {
        exportTo("case_output."+ext,gCaseMesh);
    }
}

static void exportParts(const std::string& ext) {
    if (gUserLoaded) { setStatus("分件导出只适用于建模模式（按 F5 返回）",MsgKind::Warn); return; }
    Mesh base,lid;
    buildCaseParts(gCfg,base,lid);
    if (base.triCount()==0) { setStatus("没有可导出的几何",MsgKind::Err); return; }
    std::string err;
    bool okBase=saveMeshAuto("case_bottom."+ext,base,&err);
    if (!okBase) { setStatus("底盒导出失败: "+err,MsgKind::Err); return; }
    if (lid.triCount()>0) {
        bool okLid=saveMeshAuto("case_lid."+ext,lid,&err);
        if (!okLid) { setStatus("顶盖导出失败: "+err,MsgKind::Err); return; }
        setStatus("分件导出完成: case_bottom."+ext+" ("+std::to_string(base.triCount())
                  +" 三角形) + case_lid."+ext+" ("+std::to_string(lid.triCount())+" 三角形)",MsgKind::Ok);
    } else {
        setStatus("已导出 case_bottom."+ext+" ("+std::to_string(base.triCount())
                  +" 三角形)；当前配置未启用顶盖",MsgKind::Ok);
    }
}

static void saveAs() {
    Mesh m=collectExportMesh();
    if (m.triCount()==0) { setStatus("没有可导出的几何",MsgKind::Err); return; }
    std::string def=gUserLoaded ? "model_export.stl" : "case_output.stl";
    std::string path=pickSavePath(def);
    if (path.empty()) { setStatus("已取消另存为",MsgKind::Info); return; }
    exportTo(path,m,gUserLoaded?"，未简化的原始网格":"");
}

static void openDialog() {
    std::vector<std::string> paths=pickOpenModels();
    if (paths.empty()) return;
    openModelFiles(paths);
}

static void dropCB(GLFWwindow*, int count, const char** paths) {
    if (count<=0) return;
    std::vector<std::string> v;
    for (int i=0;i<count;++i) v.push_back(paths[i]);
    openModelFiles(v);
}

static void help() {
    std::printf(
        "\n===== PCB Case Tool =====\n"
        " 左键拖拽 旋转 / 右键拖拽 平移 / 滚轮 缩放\n"
        " F5       重载配置并重建外壳\n"
        " O        打开 STL/OBJ（可多选）\n"
        " 拖放     打开一个或多个 STL/OBJ\n"
        " [ ]      切换上一个/下一个模型    A 显示全部\n"
        " S / E    快速导出 STL / OBJ\n"
        " Shift+S / Shift+E  分件导出底盒+顶盖\n"
        " Ctrl+S   另存为（自选文件名与格式）\n"
        " C 颜色开关 / W 线框 / B PCB板 / K 占位盒 / G 网格 / R 重置相机 / H 帮助\n"
        "========================\n\n");
}

static void keyCB(GLFWwindow*,int key,int,int action,int mods) {
    if (action!=GLFW_PRESS) return;
    bool shift=(mods&GLFW_MOD_SHIFT)!=0;
    bool ctrl =(mods&GLFW_MOD_CONTROL)!=0;
    switch (key) {
        case GLFW_KEY_F5: rebuildCase(); break;
        case GLFW_KEY_S:
            if (ctrl)       saveAs();
            else if (shift) exportParts("stl");
            else            quickExport("stl");
            break;
        case GLFW_KEY_E:
            if (shift) exportParts("obj");
            else       quickExport("obj");
            break;
        case GLFW_KEY_O: openDialog(); break;
        case GLFW_KEY_LEFT_BRACKET:  switchModel(-1); break;
        case GLFW_KEY_RIGHT_BRACKET: switchModel(+1); break;
        case GLFW_KEY_A: showAllModels(); break;
        case GLFW_KEY_W: gWireframe=!gWireframe; break;
        case GLFW_KEY_B: gShowBoard=!gShowBoard; break;
        case GLFW_KEY_K: gShowKeepout=!gShowKeepout; break;
        case GLFW_KEY_G: gShowGrid=!gShowGrid; break;
        case GLFW_KEY_C:
            gUseVertexColor=!gUseVertexColor;
            setStatus(std::string("顶点颜色显示: ")+(gUseVertexColor?"开（OBJ 顶点色 / MTL 材质色）":"关（使用统一颜色）"),MsgKind::Info);
            break;
        case GLFW_KEY_R: resetCamera(); break;
        case GLFW_KEY_H: gHud.toggleHelp(); help(); break;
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
    uploadMesh(g,m,gCfg.gridColor);
    g.count=m.pos.size();   // 网格用 LINES 绘制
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
#ifdef _WIN32
    setDialogOwner(glfwGetWin32Window(window));
#endif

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
    GLint uUseVertexColor=glGetUniformLocation(prog,"uUseVertexColor");

    if (!gHud.init()) std::fprintf(stderr,"[警告] 窗口内状态栏初始化失败，信息仍会输出到控制台\n");

    // 命令行参数：.ini 作为配置，多个 .stl/.obj 一起打开
    for (int i=1;i<argc;++i) {
        std::string a=argv[i];
        std::string ext=lowerExt(a);
        if (ext=="ini") gConfigPath=a;
        else if (ext=="stl" || ext=="obj") gPendingModels.push_back(a);
    }
    rebuildCase();
    buildGrid(gGridObj);
    if (!gPendingModels.empty()) openModelFiles(gPendingModels);
    else { resetCamera(); updateInfo(); }
    setStatus("就绪。拖放 STL/OBJ 到窗口，或按 H 查看窗口内帮助",MsgKind::Info);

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
        if (gShowGrid && !gWireframe) {
            glUniform1i(uUseVertexColor,0);
            glUniform3f(uColor,gCfg.gridColor.x,gCfg.gridColor.y,gCfg.gridColor.z);
            glBindVertexArray(gGridObj.vao);
            glDrawArrays(GL_LINES,0,(GLsizei)gGridObj.count);
        }
        auto drawObj=[&](DrawObj& d){
            if (!d.visible || d.count==0) return;
            glUniform1i(uUseVertexColor,(gUseVertexColor && d.hasColor)?1:0);
            glUniform3f(uColor,d.color.x,d.color.y,d.color.z);
            glBindVertexArray(d.vao);
            glDrawElements(GL_TRIANGLES,(GLsizei)d.count,GL_UNSIGNED_INT,nullptr);
        };
        if (gUserLoaded) {
            drawObj(gUserObj);          // 查看模式：只显示导入模型，不与外壳叠加
        } else {
            drawObj(gCaseObj);
            if (gShowBoard) drawObj(gBoardObj);
            if (gShowKeepout) drawObj(gKeepoutObj);
        }
        glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
        glBindVertexArray(0);

        gHud.render(w,h);              // 窗口内状态栏 / 消息 / 帮助
        glfwSwapBuffers(window);
    }

    gHud.shutdown();
    glfwTerminate();
    return 0;
}
