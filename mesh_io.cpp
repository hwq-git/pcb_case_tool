#include "mesh_io.h"
#include "mesh_formats.h"
#include "ext_formats.h"

#include <algorithm>
#include <cctype>

static std::string lowerExt(const std::string& path) {
    size_t slash=path.find_last_of("\\/");
    size_t dot=path.find_last_of('.');
    if (dot==std::string::npos || (slash!=std::string::npos && dot<slash)) return "";
    std::string e=path.substr(dot+1);
    for (size_t i=0;i<e.size();++i) e[i]=(char)std::tolower((unsigned char)e[i]);
    return e;
}

static std::string gLoadWarn;

bool loadMeshAuto(const std::string& path, Mesh& out, std::string* err) {
    std::string ext=lowerExt(path);
    gLoadWarn.clear();
    if (ext=="stl") return loadSTL(path,out,err);
    if (ext=="obj") return loadOBJ(path,out,err);
    if (ext=="ply") return loadPLY(path,out,err);
    if (ext=="off") return loadOFF(path,out,err);
    if (ext=="gltf") return loadGLTF(path,out,err);
    if (ext=="glb") return loadGLTF(path,out,err);
    if (ext=="fbx") return loadFBX(path,out,err);
    if (ext=="dae") return loadDAE(path,out,err);
    if (ext=="step"||ext=="stp") {
        bool ok=loadSTEP(path,out,err);
        gLoadWarn=stepLoadWarning();
        return ok;
    }
    if (ext=="usdz"||ext=="usda"||ext=="usd") return loadUSDZ(path,out,err);
    if (ext=="vdb") return loadVDB(path,out,err);
    if (err) *err="不支持的格式: "+(ext.empty()?"(无扩展名)":"."+ext)
                  +"（支持 STL / OBJ / PLY / OFF / glTF / GLB / FBX / DAE / STEP / STP / USDZ / USDA / USD / VDB；FBX/DAE/STEP/VDB 只读）";
    return false;
}

std::string lastLoadWarning() { return gLoadWarn; }

bool saveMeshAuto(const std::string& path, const Mesh& m, std::string* err) {    std::string ext=lowerExt(path);
    if (ext=="stl") return saveSTL(path,m,err);
    if (ext=="obj") return saveOBJ(path,m,err);
    if (ext=="ply") return savePLY(path,m,err);
    if (ext=="off") return saveOFF(path,m,err);
    if (ext=="glb") return saveGLB(path,m,err);
    if (ext=="gltf") return saveGLTF(path,m,err);
    if (ext=="usda"||ext=="usd") return saveUSDA(path,m,err);
    if (ext=="usdz") return saveUSDZ(path,m,err);
    if (err) *err="未知导出格式 ."+ext+"（支持 .stl / .obj / .ply / .off / .glb / .gltf / .usda / .usd / .usdz）";
    return false;
}

std::vector<std::string> supportedLoadExtensions() {
    return {"stl","obj","ply","off","glb","gltf","fbx","dae","step","stp","usdz","usda","usd","vdb"};
}
std::vector<std::string> supportedSaveExtensions() {
    return {"stl","obj","ply","off","glb","gltf","usda","usd","usdz"};
}

static void addFilter(std::string& s, const char* label, const char* pattern) {
    s.append(label); s.push_back('\0');
    s.append(pattern); s.push_back('\0');
}

std::string loadFilterText() {
    std::string s;
    addFilter(s,"全部可打开格式 (*.stl;*.obj;*.ply;*.off;*.glb;*.gltf;*.fbx;*.dae;*.step;*.stp;*.usdz;*.usda;*.usd;*.vdb;*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.gif)",
              "*.stl;*.obj;*.ply;*.off;*.glb;*.gltf;*.fbx;*.dae;*.step;*.stp;*.usdz;*.usda;*.usd;*.vdb;*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.gif");
    addFilter(s,"STL 文件 (*.stl)","*.stl");
    addFilter(s,"OBJ 文件 (*.obj)","*.obj");
    addFilter(s,"PLY 文件 (*.ply)","*.ply");
    addFilter(s,"OFF 文件 (*.off)","*.off");
    addFilter(s,"glTF / GLB (*.gltf;*.glb)","*.gltf;*.glb");
    addFilter(s,"Autodesk FBX (*.fbx)","*.fbx");
    addFilter(s,"COLLADA (*.dae)","*.dae");
    addFilter(s,"STEP (*.step;*.stp)","*.step;*.stp");
    addFilter(s,"USDZ / USDA / USD (*.usdz;*.usda;*.usd)","*.usdz;*.usda;*.usd");
    addFilter(s,"OpenVDB (*.vdb)","*.vdb");
    addFilter(s,"贴图文件 (*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.gif)","*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.gif");
    addFilter(s,"所有文件 (*.*)","*.*");
    s.push_back('\0');
    return s;
}

// 保存过滤器与「无扩展名时的默认后缀」共用一张表，避免两处各写一份后漂移。
struct SaveFormatDef { const char* label; const char* pattern; const char* ext; };
static const SaveFormatDef kSaveFormats[] = {
    {"二进制 STL (*.stl)",            "*.stl",        "stl"},
    {"Wavefront OBJ (*.obj)",         "*.obj",        "obj"},
    {"Stanford PLY (*.ply)",          "*.ply",        "ply"},
    {"OFF 网格 (*.off)",              "*.off",        "off"},
    {"GLB 二进制 glTF (*.glb)",       "*.glb",        "glb"},
    {"glTF 内嵌数据 (*.gltf)",        "*.gltf",       "gltf"},
    {"USDA 文本 (*.usda;*.usd)",      "*.usda;*.usd", "usda"},
    {"USDZ 包 (*.usdz)",              "*.usdz",       "usdz"},
};
static const int kSaveFormatCount = (int)(sizeof(kSaveFormats)/sizeof(kSaveFormats[0]));

std::string saveFilterText() {
    std::string s;
    for (int i=0;i<kSaveFormatCount;++i)
        addFilter(s, kSaveFormats[i].label, kSaveFormats[i].pattern);
    s.push_back('\0');
    return s;
}

std::vector<std::string> saveFilterDefaultExtensions() {
    std::vector<std::string> v;
    for (int i=0;i<kSaveFormatCount;++i) v.push_back(kSaveFormats[i].ext);
    return v;
}
