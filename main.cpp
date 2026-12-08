// ============================================================================
// PCB Case Tool - 3D 文件查看 + PCB 外壳参数化建模
// 依赖: GLFW3, GLEW, OpenGL 3.3 Core (Mesa 兼容)
// 复用自 blackhole_simulation 的 Vec3/Mat4/轨道相机
//
// 操作:
//   左键拖拽 旋转 / 右键拖拽 平移 / 滚轮 缩放
//   F5       重载配置并重建外壳（回到建模模式）
//   O        打开 STL/OBJ/PLY/OFF/glTF/GLB/FBX/DAE/STEP/USD/VDB 与贴图图片（可多选）；也可拖放多个文件到窗口
//   [ ]      多文件查看时切换上一个 / 下一个；A 显示全部
//   S / E    快速导出 STL / OBJ（查看模式导出未简化的导入模型）
//   Shift+S / Shift+E  分件导出底盒 + 顶盖
//   Ctrl+S   另存为：自选文件名与 9 种导出格式（stl/obj/ply/off/glb/gltf/usda/usd/usdz）
//   L        3D 切片层轮廓预览；F6 重新切片；, / . 上/下一层
//   P        导出切片 G-code；Shift+P SVG 叠层；Ctrl+Shift+P DXF 叠层
//   I        ImGui 参数面板（可选编译；含切片参数；ini + 快捷键始终保留）
//   C 颜色开关 / W 线框 / B PCB板 / K 占位盒 / G 网格 / R 重置相机 / H 窗口内帮助
// ============================================================================
#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include "math3d.h"
#include "mesh.h"
#include "mesh_io.h"
#include "texture_io.h"
#include "model_manager.h"
#include "case_builder.h"
#include "hud.h"
#include "file_dialog.h"
#include "ui_panel.h"
#include "slicer.h"
#include "font_io.h"

#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cctype>
#include <algorithm>
#include <numeric>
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
layout(location=3) in vec2 aUV;
uniform mat4 uVP;
uniform mat4 uModel;
out vec3 vNor;
out vec3 vWorld;
out vec3 vCol;
out vec2 vUV;
void main() {
    vNor = mat3(uModel) * aNor;
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorld = wp.xyz;
    vCol = aCol;
    vUV = aUV;
    gl_Position = uVP * wp;
}
)glsl";

static const char* OBJ_FS = R"glsl(
#version 330 core
in vec3 vNor;
in vec3 vWorld;
in vec3 vCol;
in vec2 vUV;
uniform vec3 uColor;
uniform vec3 uCamPos;
uniform float uOpacity;
uniform int uUseVertexColor;
uniform int uUseTexture;
uniform float uTexFlip;
uniform sampler2D uTex;
out vec4 FragColor;
void main() {
    vec3 base = (uUseVertexColor == 1) ? vCol : uColor;
    if (uUseTexture == 1) {
        vec2 uv = vec2(vUV.x, mix(vUV.y, 1.0 - vUV.y, uTexFlip));
        base *= texture(uTex, uv).rgb;
    }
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
struct DrawGroup { size_t start=0, count=0; int tex=-1; bool flipY=false; };

struct DrawObj {
    GLuint vao=0, vbo=0, ebo=0;
    size_t count=0;
    Vec3 color;
    bool hasColor=false;       // 网格自带逐顶点颜色
    bool visible=true;
    bool wireframe=false;
    std::string name;
    std::vector<GLuint> textures;   // 与 Mesh::textures 一一对应
    std::vector<DrawGroup> groups;  // 按贴图分组的索引区间，空表示整块无贴图
    bool hasTexture() const {
        for (size_t i=0;i<groups.size();++i) if (groups[i].tex>=0) return true;
        return false;
    }
};

static GLuint makeTextureGL(const MeshTexture& t) {
    if (t.width<=0 || t.height<=0 || t.rgba.size()<(size_t)t.width*t.height*4) return 0;
    GLuint id=0;
    glGenTextures(1,&id);
    glBindTexture(GL_TEXTURE_2D,id);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    // PNG/JPEG 解码出来的是 sRGB 字节。片元着色器末尾会做 gamma 输出，
    // 因此纹理必须用 sRGB 内部格式让 GL 先转成线性，否则颜色会被二次提亮、发白。
    glTexImage2D(GL_TEXTURE_2D,0,GL_SRGB8_ALPHA8,t.width,t.height,0,
                 GL_RGBA,GL_UNSIGNED_BYTE,t.rgba.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D,0);
    return id;
}

static void uploadMesh(DrawObj& d, const Mesh& m, Vec3 color) {
    if (d.vao) { glDeleteVertexArrays(1,&d.vao); glDeleteBuffers(1,&d.vbo); glDeleteBuffers(1,&d.ebo); }
    for (size_t i=0;i<d.textures.size();++i) if (d.textures[i]) glDeleteTextures(1,&d.textures[i]);
    d.textures.clear(); d.groups.clear();
    d.vao=d.vbo=d.ebo=0; d.count=0; d.hasColor=m.hasColors();
    // 贴图由 vCol × texel 得到；有贴图时用白色，避免再叠加配置色导致偏色
    d.color=m.hasTextures()?Vec3(1,1,1):color;
    if (m.pos.empty()) return;
    std::vector<float> data;
    data.reserve(m.pos.size()*11);
    for (size_t i=0;i<m.pos.size();++i) {
        data.push_back(m.pos[i].x); data.push_back(m.pos[i].y); data.push_back(m.pos[i].z);
        data.push_back(m.nor[i].x); data.push_back(m.nor[i].y); data.push_back(m.nor[i].z);
        Vec3 c=d.hasColor ? m.col[i] : Vec3(1,1,1);
        data.push_back(c.x);    data.push_back(c.y);    data.push_back(c.z);
        Vec2 uv=(m.hasUV() && !m.uv.empty()) ? m.uv[i] : Vec2(0,0);
        data.push_back(uv.x);   data.push_back(uv.y);
    }
    // 索引按贴图分组重排，一次 draw call 只绑定一张纹理
    std::vector<uint32_t> idx(m.idx);
    if (m.hasTextures()) {
        std::iota(idx.begin(),idx.end(),(uint32_t)0);
        std::stable_sort(idx.begin(),idx.end(),[&](uint32_t a,uint32_t b){
            int ta=m.texId[a], tb=m.texId[b];
            if (ta<0 || ta>=(int)m.textures.size()) ta=-1;
            if (tb<0 || tb>=(int)m.textures.size()) tb=-1;
            return ta<tb;
        });
    }
    for (size_t i=0;i<m.textures.size();++i) d.textures.push_back(makeTextureGL(m.textures[i]));
    for (size_t i=0;i<idx.size();) {
        int id=m.hasTextures()?m.texId[idx[i]]:-1;
        if (id<0 || id>=(int)m.textures.size()) id=-1;
        size_t j=i+1;
        while (j<idx.size()) {
            int id2=m.hasTextures()?m.texId[idx[j]]:-1;
            if (id2<0 || id2>=(int)m.textures.size()) id2=-1;
            if (id2!=id) break;
            ++j;
        }
        DrawGroup g; g.start=i; g.count=j-i; g.tex=(id>=0 && d.textures[id])?id:-1;
        if (id>=0) g.flipY=m.textures[id].flipY;
        d.groups.push_back(g);
        i=j;
    }
    glGenVertexArrays(1,&d.vao); glGenBuffers(1,&d.vbo); glGenBuffers(1,&d.ebo);
    glBindVertexArray(d.vao);
    glBindBuffer(GL_ARRAY_BUFFER,d.vbo);
    glBufferData(GL_ARRAY_BUFFER,data.size()*sizeof(float),data.data(),GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,44,(void*)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,44,(void*)12);
    glEnableVertexAttribArray(2); glVertexAttribPointer(2,3,GL_FLOAT,GL_FALSE,44,(void*)24);
    glEnableVertexAttribArray(3); glVertexAttribPointer(3,2,GL_FLOAT,GL_FALSE,44,(void*)36);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,d.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,idx.size()*sizeof(uint32_t),idx.data(),GL_STATIC_DRAW);
    d.count=idx.size();
    glBindVertexArray(0);
}

// ---------------- 全局状态 ----------------
static CaseConfig gCfg;
static Mesh gCaseMesh, gBoardMesh, gKeepoutMesh, gUserMesh;
static DrawObj gCaseObj, gBoardObj, gKeepoutObj, gUserObj, gGridObj;
static DrawObj gSliceObj, gSliceNearObj;       // 当前层 / 相邻层轮廓
static SliceConfig gSliceCfg;                  // 切片参数（ini + ImGui 面板）
static SliceResult gSlices;                    // 切片结果
static bool gShowSlices=false;
static int  gSliceLayer=0;
static bool gShowBoard=true, gShowKeepout=false, gWireframe=false, gShowGrid=true;
static bool gUseVertexColor=true;          // C 键切换：优先用 OBJ 顶点色 / MTL 材质色
static bool gUserLoaded=false;
static std::string gConfigPath="config.ini";
// 输出目录前缀：默认空（写到当前工作目录）。只读/还原环境下可用
// --outdir <dir> 或环境变量 PCB_CASE_OUTDIR 指定到可写位置，
// 所有默认导出文件名（case_output/model_export/slice_output/panel_export）都会拼上此前缀。
static std::string gOutDir;
static std::vector<std::string> gPendingModels;
static ModelManager gModels(40000);        // 加载 / 简化 / 排布 / 导出网格收集
static UiPanel gUi;                        // 可选 ImGui 面板（关闭时所有接口无副作用）
static Hud gHud;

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
        if (gModels.activeIndex()<0) s += "全部 "+std::to_string(gModels.count())+" 个模型";
        else s += "模型 "+std::to_string(gModels.activeIndex()+1)+"/"
                +std::to_string(gModels.count())+": "+gModels.activeName();
        s += "  |  显示 "+std::to_string(gUserMesh.triCount())+" 三角形";
    } else {
        s += "建模模式  |  配置 "+baseName(gConfigPath)+"  |  shape="+gCfg.shape
           + "  |  "+std::to_string(gCaseMesh.triCount())+" 三角形";
    }
    if (gShowSlices && !gSlices.layers.empty())
        s += "  |  切片 " + std::to_string(gSliceLayer + 1) + "/" + std::to_string(gSlices.layerCount()) + " 层";
    gHud.setInfo(s);
    gHud.setHint("F5 重建  S/E 导出  L 切片  ,/. 翻层  P G-code  I ImGui  Ctrl+S 另存为  H 帮助");
}

static void resetCamera() {
    const Mesh& ref = gUserLoaded ? gUserMesh : gCaseMesh;
    Vec3 lo,hi; meshBounds(ref,lo,hi);
    gTarget=Vec3((lo.x+hi.x)*0.5f,(lo.y+hi.y)*0.5f,(lo.z+hi.z)*0.5f);
    float span=std::max(hi.x-lo.x,std::max(hi.y-lo.y,hi.z-lo.z));
    // 最小距离不能太大：几毫米~几厘米的模型会被推到 20 单位外变成一个小点
    gDist=std::max(2.0f, span*1.8f);
    gYaw=0.7f; gPitch=0.32f;
}
static Vec3 cameraPos() {
    float cp=std::cos(gPitch);
    return Vec3(gTarget.x+gDist*cp*std::sin(gYaw),
                gTarget.y+gDist*std::sin(gPitch),
                gTarget.z+gDist*cp*std::cos(gYaw));
}

static void cursorCB(GLFWwindow* w, double x, double y) {
    gUi.onCursor(w,x,y);
    if (gUi.wantCaptureMouse()) { gLastX=x; gLastY=y; return; }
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
static void mouseCB(GLFWwindow* w,int button,int action,int mods) {
    gUi.onMouse(w,button,action,mods);
    if (gUi.wantCaptureMouse()) { gDragRotate=false; gDragPan=false; return; }
    if (button==GLFW_MOUSE_BUTTON_LEFT)  gDragRotate=(action==GLFW_PRESS);
    if (button==GLFW_MOUSE_BUTTON_RIGHT) gDragPan=(action==GLFW_PRESS);
    if (action==GLFW_PRESS) glfwGetCursorPos(w,&gLastX,&gLastY);
}
static void scrollCB(GLFWwindow* w,double x,double y) {
    gUi.onScroll(w,x,y);
    if (gUi.wantCaptureMouse()) return;
    gDist *= std::pow(0.88f,(float)y);
    if (gDist<5.0f) gDist=5.0f;
    if (gDist>500.0f) gDist=500.0f;
}

static void charCB(GLFWwindow* w,unsigned int codepoint) {
    gUi.onChar(w,codepoint);
}

static void rebuildMeshes() {
    gModels.clear(); gUserLoaded=false;   // 回到建模模式
    buildCase(gCfg,gCaseMesh);
    buildBoard(gCfg,gBoardMesh);
    buildComponentBox(gCfg,gKeepoutMesh);
    uploadMesh(gCaseObj,gCaseMesh,gCfg.caseColor);
    uploadMesh(gBoardObj,gBoardMesh,gCfg.boardColor);
    uploadMesh(gKeepoutObj,gKeepoutMesh,gCfg.keepoutColor);
    setStatus("外壳已重建: "+std::to_string(gCaseMesh.triCount())+" 三角形",MsgKind::Ok);
    updateInfo();
}
static void rebuildCase() {
    std::string err;
    if (!loadConfig(gConfigPath,gCfg,&err)) {
        setStatus("配置错误: "+err,MsgKind::Err); return;
    }
    gModels.setPreserveOriginalCoords(gCfg.exportOriginalCoords);
    rebuildMeshes();
    gUi.syncFrom(gCfg);
}
static void applyPanelConfig(const CaseConfig& cfg) {
    gCfg=cfg;
    rebuildMeshes();
    setStatus("ImGui 参数已应用（ini 文件未改动，F5 仍可回读配置）",MsgKind::Ok);
}

// 按当前显示范围上传模型（显示网格由 ModelManager 合并）
static void refreshUserView(bool resetCam) {
    gUserMesh.clear();
    mergeMesh(gUserMesh,gModels.displayMesh());
    gUserMesh.name="UserModel";
    uploadMesh(gUserObj,gUserMesh,gCfg.modelColor);
    gUserLoaded=!gModels.empty();
    if (resetCam) resetCamera();
    updateInfo();
}

static void openModelFiles(const std::vector<std::string>& paths) {
    OpenReport report=gModels.openFiles(paths);
    for (size_t i=0;i<report.errors.size();++i)
        setStatus(report.errors[i],MsgKind::Err);
    for (size_t i=0;i<report.warnings.size();++i)
        setStatus(report.warnings[i],MsgKind::Warn);
    if (report.loaded==0) { setStatus("没有成功加载任何模型",MsgKind::Err); return; }
    refreshUserView(true);
    std::string msg="已加载 "+std::to_string(report.loaded)+" 个文件，"
                  + std::to_string(report.origTris)+" → "+std::to_string(report.shownTris)+" 三角形";
    if (report.simplified>0) msg += "（"+std::to_string(report.simplified)+" 个已简化显示，导出仍用原始网格）";
    if (report.colored>0) msg += "；"+std::to_string(report.colored)+" 个含颜色（按 C 切换）";
    if (report.textured>0) msg += "；"+std::to_string(report.textured)+" 个含贴图";
    if (report.failed>0) msg += "；"+std::to_string(report.failed)+" 个失败";
    setStatus(msg,MsgKind::Ok);
}

static void switchModel(int delta) {
    if (gModels.empty()) { setStatus("当前没有已加载的模型",MsgKind::Warn); return; }
    gModels.selectNext(delta);
    refreshUserView(true);
    setStatus("查看 "+std::to_string(gModels.activeIndex()+1)+"/"+std::to_string(gModels.count())
              +": "+gModels.activeName()
              +" ("+std::to_string(gModels.triCount(gModels.activeIndex()))+" 三角形)",MsgKind::Info);
}

static void showAllModels() {
    if (gModels.empty()) { setStatus("当前没有已加载的模型",MsgKind::Warn); return; }
    gModels.selectAll();
    refreshUserView(true);
    setStatus("显示全部 "+std::to_string(gModels.count())+" 个模型",MsgKind::Info);
}

// 把默认导出文件名拼上输出目录前缀（gOutDir 空时即当前目录）。
static std::string outPath(const std::string& name) {
    if (gOutDir.empty()) return name;
    if (gOutDir.back()=='/' || gOutDir.back()=='\\') return gOutDir+name;
    return gOutDir+"/"+name;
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
        Mesh m=gModels.exportMesh();
        exportTo(outPath("model_export."+ext),m,"，未简化的原始网格");
    } else {
        exportTo(outPath("case_output."+ext),gCaseMesh);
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
        // 顶盖在装配坐标里悬在墙体顶部，打印前需要落到热床（minY -> 0）
        Vec3 lo,hi; meshBounds(lid,lo,hi);
        if (lo.y > 0.001f) lid.translate(Vec3(0.0f,-lo.y,0.0f));
        bool okLid=saveMeshAuto("case_lid."+ext,lid,&err);
        if (!okLid) { setStatus("顶盖导出失败: "+err,MsgKind::Err); return; }
        setStatus("分件导出完成: case_bottom."+ext+" ("+std::to_string(base.triCount())
                  +" 三角形) + case_lid."+ext+" ("+std::to_string(lid.triCount())
                  +" 三角形，已落到打印床)",MsgKind::Ok);
    } else {
        setStatus("已导出 case_bottom."+ext+" ("+std::to_string(base.triCount())
                  +" 三角形)；当前配置未启用顶盖",MsgKind::Ok);
    }
}

// ---------------- 3D 打印切片 ----------------
// 当前层用橙色、相邻层用淡蓝色轮廓；略微抬高 0.05mm 避免与原网格 z-fighting。
static void refreshSlicePreview() {
    const auto collect=[](Mesh& dst, const SliceLayer& L) {
        const float y = L.y + 0.05f;
        for (size_t k = 0; k < L.outlines.size(); ++k) {
            const std::vector<Vec3>& p = L.outlines[k].pts;
            const size_t segs = L.outlines[k].closed ? p.size()
                              : (p.size() > 1 ? p.size() - 1 : 0);
            for (size_t j = 0; j < segs; ++j) {
                const Vec3& a = p[j];
                const Vec3& b = p[(j + 1) % p.size()];
                const uint32_t base = (uint32_t)dst.pos.size();
                dst.pos.push_back(Vec3(a.x, y, a.z)); dst.nor.push_back(Vec3(0, 1, 0));
                dst.pos.push_back(Vec3(b.x, y, b.z)); dst.nor.push_back(Vec3(0, 1, 0));
                dst.idx.push_back(base); dst.idx.push_back(base + 1);
            }
        }
    };
    Mesh cur, adjacent;   // 不要用 near 作变量名：Windows 头文件把它定义成宏
    const int n = (int)gSlices.layerCount();
    for (int d = -1; d <= 1; ++d) {
        const int i = gSliceLayer + d;
        if (i < 0 || i >= n) continue;
        collect(d == 0 ? cur : adjacent, gSlices.layers[i]);
    }
    uploadMesh(gSliceObj, cur, Vec3(1.0f, 0.32f, 0.03f));
    gSliceObj.count = cur.pos.size();
    uploadMesh(gSliceNearObj, adjacent, Vec3(0.15f, 0.45f, 0.95f));
    gSliceNearObj.count = adjacent.pos.size();
}

static void rebuildSlices(bool quiet=false) {
    // 用未简化的原始网格切片，保证打印精度与导出一致
    const Mesh src = gUserLoaded ? gModels.exportMesh() : gCaseMesh;
    const bool firstSlice = gSlices.layers.empty();
    std::string err;
    if (!sliceMesh(src, gSliceCfg, gSlices, &err)) {
        setStatus("切片失败: " + err, MsgKind::Err); return;
    }
    const int n = (int)gSlices.layerCount();
    // 首次切片默认落在中间层：轮廓在模型腰部，比贴床的第一层更容易看清
    if (firstSlice) gSliceLayer = n / 2;
    if (gSliceLayer >= n) gSliceLayer = n - 1;
    if (gSliceLayer < 0) gSliceLayer = 0;
    refreshSlicePreview();
    gUi.syncSliceFrom(gSliceCfg);
    if (!quiet)
        setStatus("切片完成: " + std::to_string(n) + " 层，层高 "
                  + std::to_string(gSliceCfg.layerHeight) + " mm；按 L 预览 / P 导出 G-code", MsgKind::Ok);
    updateInfo();
}

static void toggleSlices() {
    if (!gShowSlices) {
        if (gSlices.layers.empty()) rebuildSlices(true);
        if (gSlices.layers.empty()) return;
    }
    gShowSlices = !gShowSlices;
    setStatus(std::string("切片层轮廓预览: ") + (gShowSlices ? "开（橙色当前层 / 蓝色相邻层）" : "关"), MsgKind::Info);
    updateInfo();
}

static void stepSliceLayer(int delta) {
    if (gSlices.layers.empty()) { setStatus("还没有切片，按 L 生成", MsgKind::Warn); return; }
    const int n = (int)gSlices.layerCount();
    int v = gSliceLayer + delta;
    if (v < 0) v = 0;
    if (v >= n) v = n - 1;
    if (v != gSliceLayer) { gSliceLayer = v; refreshSlicePreview(); }
    setStatus("切片层 " + std::to_string(gSliceLayer + 1) + "/" + std::to_string(n)
              + "  高度 " + std::to_string(gSlices.layers[gSliceLayer].y) + " mm", MsgKind::Info);
    updateInfo();
}

static void exportSlice(int kind) {
    if (gSlices.layers.empty()) rebuildSlices(true);
    if (gSlices.layers.empty()) return;
    const char* names[3] = { "slice_output.gcode", "slice_output.svg", "slice_output.dxf" };
    std::string err;
    bool ok = false;
    if      (kind == 0) ok = saveGCode(outPath(names[0]), gSlices, &err);
    else if (kind == 1) ok = saveSliceSVG(outPath(names[1]), gSlices, &err);
    else                ok = saveSliceDXF(outPath(names[2]), gSlices, &err);
    setStatus(ok ? std::string("已导出 ") + outPath(names[kind]) + "（"
                   + std::to_string(gSlices.layerCount()) + " 层）"
                 : std::string("切片导出失败: ") + err, ok ? MsgKind::Ok : MsgKind::Err);
}

static void saveAs() {
    Mesh m=gUserLoaded ? gModels.exportMesh() : gCaseMesh;
    if (m.triCount()==0) { setStatus("没有可导出的几何",MsgKind::Err); return; }
    std::string def=gUserLoaded ? outPath("model_export.stl") : outPath("case_output.stl");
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
        " O        打开 STL/OBJ/PLY/OFF/glTF/GLB/FBX/DAE/STEP/USD/VDB 与贴图图片（可多选）\n"
        " 拖放     打开一个或多个 3D 模型（可搭配图片作贴图）\n"
        " [ ]      切换上一个/下一个模型    A 显示全部\n"
        " S / E    快速导出 STL / OBJ\n"
        " Shift+S / Shift+E  分件导出底盒+顶盖\n"
        " Ctrl+S   另存为（可选 9 种格式：stl/obj/ply/off/glb/gltf/usda/usd/usdz）\n"
        " L        切片层轮廓预览（橙色当前层 / 蓝色相邻层）；F6 重新切片\n"
        " , / .    切片上一层 / 下一层\n"
        " P        导出切片 G-code；Shift+P 导出 SVG 叠层；Ctrl+Shift+P 导出 DXF\n"
        " I        ImGui 参数面板（含切片参数；若已编译启用）\n"
        " C 颜色开关 / W 线框 / B PCB板 / K 占位盒 / G 网格 / R 重置相机 / H 帮助\n"
        "========================\n\n");
}

static bool shiftFrom(int mods) { return (mods&GLFW_MOD_SHIFT)!=0; }
static bool ctrlFrom(int mods) { return (mods&GLFW_MOD_CONTROL)!=0; }

static void keyCB(GLFWwindow* w,int key,int scancode,int action,int mods) {
    gUi.onKey(w,key,scancode,action,mods);
    if (action!=GLFW_PRESS) return;
    // I 键在面板输入文本以外的任何时候都能开关面板（包括 ImGui 捕获键盘时）
    if (key==GLFW_KEY_I && !ctrlFrom(mods) && !shiftFrom(mods) && !gUi.wantTextInput()) {
        gUi.toggle(); return;
    }
    if (gUi.wantCaptureKeyboard()) return;   // 面板输入时不触发其它快捷键
    bool shift=shiftFrom(mods);
    bool ctrl=ctrlFrom(mods);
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
        case GLFW_KEY_L: toggleSlices(); break;
        case GLFW_KEY_F6: rebuildSlices(); break;
        case GLFW_KEY_COMMA:  stepSliceLayer(-1); break;
        case GLFW_KEY_PERIOD: stepSliceLayer(+1); break;
        case GLFW_KEY_P:
            if (ctrl && shift) exportSlice(2);
            else if (shift)    exportSlice(1);
            else               exportSlice(0);
            break;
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

    // 供文档校验脚本使用：打印真实支持的扩展名，避免 README 与代码漂移
    if (argc>1 && std::string(argv[1])=="--formats") {
        std::vector<std::string> le=supportedLoadExtensions();
        std::vector<std::string> se=supportedSaveExtensions();
        std::printf("LOAD_COUNT=%d\n", (int)le.size());
        std::printf("LOAD=");
        for (size_t i=0;i<le.size();++i) std::printf("%s%s", i?",":"", le[i].c_str());
        std::printf("\nSAVE_COUNT=%d\n", (int)se.size());
        std::printf("SAVE=");
        for (size_t i=0;i<se.size();++i) std::printf("%s%s", i?",":"", se[i].c_str());
        std::printf("\nSAVE_FILTER_COUNT=%d\n", (int)saveFilterDefaultExtensions().size());
        return 0;
    }

    // 无头检查：pcb_case --info <文件> 只加载并打印面数/包围盒/加载警告，不建窗口。
    // 方便在真实 DCC/CAD 文件上核对「装配变换是否生效」「单位是否换算」。
    if (argc>2 && std::string(argv[1])=="--info") {
        Mesh m; std::string err;
        if (!loadMeshAuto(argv[2], m, &err)) {
            std::printf("INFO_OK=0\nINFO_ERR=%s\n", err.c_str());
            return 2;
        }
        Vec3 lo,hi; meshBounds(m,lo,hi);
        std::printf("INFO_OK=1\n");
        std::printf("INFO_TRIS=%d\n", (int)m.triCount());
        std::printf("INFO_BBOX=%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n",
                    lo.x,lo.y,lo.z,hi.x,hi.y,hi.z);
        std::printf("INFO_SIZE=%.4f,%.4f,%.4f\n", hi.x-lo.x,hi.y-lo.y,hi.z-lo.z);
        std::printf("INFO_WARN=%s\n", lastLoadWarning().empty()?"(none)":lastLoadWarning().c_str());
        // 有符号体积（散度定理）：闭合实体的体积应当为正且量级合理；
        // 面错位、绕序翻转、实例重复都会立刻把体积搞成 0 / 负数 / 离谱值。
        {
            double vol = 0.0;
            for (size_t i = 0; i + 2 < m.idx.size(); i += 3) {
                const uint32_t a = m.idx[i], b = m.idx[i+1], c = m.idx[i+2];
                if (a >= m.pos.size() || b >= m.pos.size() || c >= m.pos.size()) continue;
                const Vec3& p0 = m.pos[a];
                const Vec3& p1 = m.pos[b];
                const Vec3& p2 = m.pos[c];
                vol += dot(p0, cross(p1, p2)) / 6.0;
            }
            std::printf("INFO_VOLUME=%.2f\n", vol);
        }
        if (m.hasColors()) std::printf("INFO_COLORS=1\n");
        return 0;
    }

    // 诊断模式：pcb_case --diag 尝试创建 OpenGL 上下文并打印版本/渲染器，
    // 用于判断当前机器该用「硬件加速版」还是「软件渲染版」。不进入主循环。
    if (argc>1 && std::string(argv[1])=="--diag") {
        if (!glfwInit()) { std::printf("DIAG_GLFW=0\nDIAG_ERR=GLFW 初始化失败\n"); return 1; }
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);
        glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_VISIBLE,GLFW_FALSE);
        GLFWwindow* w=glfwCreateWindow(320,240,"diag",nullptr,nullptr);
        if (!w) {
            std::printf("DIAG_GLFW=1\nDIAG_CTX=0\nDIAG_ERR=无法创建 OpenGL 3.3 Core 上下文\n");
            std::printf("DIAG_ADVICE=当前显卡驱动不支持 OpenGL 3.3 Core，请改用「软件渲染版」\n");
            glfwTerminate();
            return 1;
        }
        glfwMakeContextCurrent(w);
        const GLubyte* ver=glGetString(GL_VERSION);
        const GLubyte* ren=glGetString(GL_RENDERER);
        const GLubyte* ven=glGetString(GL_VENDOR);
        const char* vs=ver?(const char*)ver:"(未知)";
        const char* rs=ren?(const char*)ren:"(未知)";
        const char* ns=ven?(const char*)ven:"(未知)";
        std::printf("DIAG_GLFW=1\nDIAG_CTX=1\n");
        std::printf("DIAG_VENDOR=%s\n", ns);
        std::printf("DIAG_RENDERER=%s\n", rs);
        std::printf("DIAG_VERSION=%s\n", vs);
        // 解析主次版本号判断是否真 ≥3.3（驱动可能返回 "3.3.0"、"4.6 (Compatibility)" 等）
        int major=0,minor=0;
        {
            const char* p=vs;
            while (*p && (*p<'0'||*p>'9')) ++p;
            major=atoi(p);
            while (*p && *p!='.') ++p;
            if (*p=='.') { ++p; minor=atoi(p); }
        }
        bool ok=(major>3)||(major==3&&minor>=3);
        std::printf("DIAG_GL33=%d\n", ok?1:0);
        std::printf("DIAG_ADVICE=%s\n", ok?"OpenGL 3.3+ 可用，可用「硬件加速版」":"OpenGL 版本过低，请改用「软件渲染版」");
        glfwDestroyWindow(w);
        glfwTerminate();
        return ok?0:2;
    }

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
    setDialogOwner(nullptr);   // tinyfiledialogs 自管理父窗口，此调用保留为空实现
#endif

    glfwSetCursorPosCallback(window,cursorCB);
    glfwSetMouseButtonCallback(window,mouseCB);
    glfwSetScrollCallback(window,scrollCB);
    glfwSetKeyCallback(window,keyCB);
    glfwSetCharCallback(window,charCB);
    glfwSetDropCallback(window,dropCB);

    GLuint prog=makeProgram(OBJ_VS,OBJ_FS);
    GLint uVP=glGetUniformLocation(prog,"uVP");
    GLint uModel=glGetUniformLocation(prog,"uModel");
    GLint uColor=glGetUniformLocation(prog,"uColor");
    GLint uCamPos=glGetUniformLocation(prog,"uCamPos");
    GLint uUseVertexColor=glGetUniformLocation(prog,"uUseVertexColor");
    GLint uUseTexture=glGetUniformLocation(prog,"uUseTexture");
    GLint uTexFlip=glGetUniformLocation(prog,"uTexFlip");
    GLint uTex=glGetUniformLocation(prog,"uTex");

    if (!gHud.init()) std::fprintf(stderr,"[警告] 窗口内状态栏初始化失败，信息仍会输出到控制台\n");
    // ImGui 可选面板：初始化失败也不影响 ini + 快捷键方案。
    // 中文字体按平台探测（Windows simhei / Linux wqy-noto / macOS PingFang），缺字体回退内置字形。
    if (!gUi.init(window, findSystemCJKFont()))
        std::fprintf(stderr,"[警告] ImGui 面板初始化失败，继续使用 ini + 快捷键\n");

    // 输出目录：--outdir <dir> 优先，其次环境变量 PCB_CASE_OUTDIR。
    // 只读/还原环境下把导出文件与 ini 指到可写位置，避免写当前目录失败。
    {
        const char* env=std::getenv("PCB_CASE_OUTDIR");
        if (env && *env) gOutDir=env;
    }
    // 命令行参数：.ini 作为配置，--outdir 指定输出目录，其余按扩展名分派多个模型
    std::vector<std::string> modelExts=supportedLoadExtensions();
    for (int i=1;i<argc;++i) {
        std::string a=argv[i];
        if (a=="--outdir" && i+1<argc) { gOutDir=argv[++i]; continue; }
        if (a.rfind("--outdir=",0)==0) { gOutDir=a.substr(9); continue; }
        std::string ext=lowerExt(a);
        if (ext=="ini") gConfigPath=a;
        else if (std::find(modelExts.begin(),modelExts.end(),ext)!=modelExts.end()
                 || isTexturePath(a))
            gPendingModels.push_back(a);
    }
    if (!gOutDir.empty())
        setStatus("输出目录: "+gOutDir,MsgKind::Info);
    rebuildCase();
    std::string sliceErr;
    loadSliceConfig(gConfigPath, gSliceCfg, &sliceErr);   // 缺 slice_* 键时沿用默认值
    gUi.syncSliceFrom(gSliceCfg);
    buildGrid(gGridObj);
    if (!gPendingModels.empty()) openModelFiles(gPendingModels);
    else { resetCamera(); updateInfo(); }
    setStatus("就绪。拖放 3D 模型到窗口，按 I 打开参数面板，或按 H 查看帮助",MsgKind::Info);

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glClearColor(0.09f,0.10f,0.12f,1.0f);

    UiPanel::Callbacks uiCb;
    uiCb.apply=applyPanelConfig;
    uiCb.reload=rebuildCase;
    uiCb.select=[](int idx){
        if (idx<0) showAllModels();
        else if (!gModels.empty()) {
            gModels.selectIndex(idx);
            refreshUserView(true);
            setStatus("查看 "+std::to_string(idx+1)+"/"+std::to_string(gModels.count())
                      +": "+gModels.activeName(),MsgKind::Info);
        }
    };
    uiCb.exportMesh=[](const std::string& ext){
        if (ext.empty()) { setStatus("导出格式不能为空",MsgKind::Err); return; }
        Mesh em=gUserLoaded?gModels.exportMesh():gCaseMesh;
        exportTo(outPath("panel_export."+ext),em,gUserLoaded?"，未简化的原始网格":"");
    };
    uiCb.applySlice=[](const SliceConfig& c){ gSliceCfg=c; rebuildSlices(); };
    uiCb.setSliceLayer=[](int layer){
        if (gSlices.layers.empty()) return;
        gSliceLayer=std::max(0,std::min(layer,(int)gSlices.layerCount()-1));
        refreshSlicePreview(); updateInfo();
    };
    uiCb.exportSlice=[](int kind){ exportSlice(kind); };

    Mat4 identity;
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        gUi.beginFrame();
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
        glUniform1i(uTex,0);   // sampler2D 使用纹理单元 0

        if (gWireframe) glPolygonMode(GL_FRONT_AND_BACK,GL_LINE);
        if (gShowGrid && !gWireframe) {
            glUniform1i(uUseVertexColor,0);
            glUniform1i(uUseTexture,0);
            glUniform3f(uColor,gCfg.gridColor.x,gCfg.gridColor.y,gCfg.gridColor.z);
            glBindVertexArray(gGridObj.vao);
            glDrawArrays(GL_LINES,0,(GLsizei)gGridObj.count);
        }
        auto drawObj=[&](DrawObj& d){
            if (!d.visible || d.count==0) return;
            glUniform1i(uUseVertexColor,(gUseVertexColor && d.hasColor)?1:0);
            glUniform3f(uColor,d.color.x,d.color.y,d.color.z);
            glBindVertexArray(d.vao);
            if (d.groups.empty()) {
                glUniform1i(uUseTexture,0);
                glDrawElements(GL_TRIANGLES,(GLsizei)d.count,GL_UNSIGNED_INT,nullptr);
                return;
            }
            for (size_t i=0;i<d.groups.size();++i) {
                const DrawGroup& g=d.groups[i];
                if (!g.count) continue;
                int tex=g.tex;
                glUniform1i(uUseTexture,(tex>=0 && tex<(int)d.textures.size())?1:0);
                if (tex>=0) {
                    glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D,d.textures[tex]);
                    glUniform1f(uTexFlip,g.flipY?1.0f:0.0f);
                }
                glDrawElements(GL_TRIANGLES,(GLsizei)g.count,GL_UNSIGNED_INT,
                               (const void*)(g.start*sizeof(uint32_t)));
            }
        };
        if (gUserLoaded) {
            drawObj(gUserObj);          // 查看模式：只显示导入模型，不与外壳叠加
        } else {
            drawObj(gCaseObj);
            if (gShowBoard) drawObj(gBoardObj);
            if (gShowKeepout) drawObj(gKeepoutObj);
        }
        glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
        if (gShowSlices && !gSlices.layers.empty()) {
            glDisable(GL_DEPTH_TEST);   // 切片轮廓始终可见，便于逐层检查外壳是否包住 PCB
            auto drawSliceLines=[&](DrawObj& d) {
                if (d.count == 0) return;
                glUniform1i(uUseVertexColor, 0);
                glUniform1i(uUseTexture, 0);
                glUniform3f(uColor, d.color.x, d.color.y, d.color.z);
                glBindVertexArray(d.vao);
                glDrawArrays(GL_LINES, 0, (GLsizei)d.count);
            };
            drawSliceLines(gSliceNearObj);
            drawSliceLines(gSliceObj);
            glEnable(GL_DEPTH_TEST);
        }
        glBindVertexArray(0);

        gHud.render(w,h);              // 窗口内状态栏 / 消息 / 帮助
        if (gUi.visible()) {
            std::vector<UiModelItem> items;
            std::vector<std::string> ns=gModels.names();
            for (size_t i=0;i<ns.size();++i) {
                UiModelItem item;
                item.name=ns[i]; item.tris=gModels.triCount((int)i);
                items.push_back(item);
            }
            UiSliceInfo si;
            si.available=!gSlices.layers.empty();
            si.layer=gSliceLayer;
            si.count=(int)gSlices.layerCount();
            gUi.draw(gCfg,items,gModels.activeIndex(),si,uiCb);
        }
        gUi.endFrame();
        glfwSwapBuffers(window);
    }

    gUi.shutdown();
    gHud.shutdown();
    glfwTerminate();
    return 0;
}
