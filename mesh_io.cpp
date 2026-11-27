#include "mesh_io.h"
#include "mesh_formats.h"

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

bool loadMeshAuto(const std::string& path, Mesh& out, std::string* err) {
    std::string ext=lowerExt(path);
    if (ext=="stl") return loadSTL(path,out,err);
    if (ext=="obj") return loadOBJ(path,out,err);
    if (ext=="ply") return loadPLY(path,out,err);
    if (ext=="off") return loadOFF(path,out,err);
    if (ext=="gltf") return loadGLTF(path,out,err);
    if (ext=="glb") return loadGLTF(path,out,err);
    if (err) *err="不支持的格式: "+(ext.empty()?"(无扩展名)":"."+ext)
                  +"（支持 STL / OBJ / PLY / OFF / glTF / GLB）";
    return false;
}

bool saveMeshAuto(const std::string& path, const Mesh& m, std::string* err) {
    std::string ext=lowerExt(path);
    if (ext=="stl") return saveSTL(path,m,err);
    if (ext=="obj") return saveOBJ(path,m,err);
    if (ext=="ply") return savePLY(path,m,err);
    if (ext=="off") return saveOFF(path,m,err);
    if (ext=="glb") return saveGLB(path,m,err);
    if (ext=="gltf") return saveGLTF(path,m,err);
    if (err) *err="未知导出格式 ."+ext+"（支持 .stl / .obj / .ply / .off / .glb / .gltf）";
    return false;
}

std::vector<std::string> supportedLoadExtensions() {
    return {"stl","obj","ply","off","glb","gltf"};
}
std::vector<std::string> supportedSaveExtensions() {
    return {"stl","obj","ply","off","glb","gltf"};
}

static void addFilter(std::string& s, const char* label, const char* pattern) {
    s.append(label); s.push_back('\0');
    s.append(pattern); s.push_back('\0');
}

std::string loadFilterText() {
    std::string s;
    addFilter(s,"3D 模型与贴图 (*.stl;*.obj;*.ply;*.off;*.glb;*.gltf;*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.gif)",
              "*.stl;*.obj;*.ply;*.off;*.glb;*.gltf;*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.gif");
    addFilter(s,"STL 文件 (*.stl)","*.stl");
    addFilter(s,"OBJ 文件 (*.obj)","*.obj");
    addFilter(s,"PLY 文件 (*.ply)","*.ply");
    addFilter(s,"OFF 文件 (*.off)","*.off");
    addFilter(s,"glTF / GLB (*.gltf;*.glb)","*.gltf;*.glb");
    addFilter(s,"贴图文件 (*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.gif)","*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.gif");
    addFilter(s,"所有文件 (*.*)","*.*");
    s.push_back('\0');
    return s;
}

std::string saveFilterText() {
    std::string s;
    addFilter(s,"二进制 STL (*.stl)","*.stl");
    addFilter(s,"Wavefront OBJ (*.obj)","*.obj");
    addFilter(s,"Stanford PLY (*.ply)","*.ply");
    addFilter(s,"OFF 网格 (*.off)","*.off");
    addFilter(s,"GLB 二进制 glTF (*.glb)","*.glb");
    addFilter(s,"glTF 内嵌数据 (*.gltf)","*.gltf");
    s.push_back('\0');
    return s;
}
