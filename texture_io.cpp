// 贴图解码：vendored stb_image（public domain / MIT，见 third_party/stb/stb_image.h 头注释）。
// 放在独立编译单元，第三方源码不跟随项目的 -Wall -Wextra。
#include "texture_io.h"

#include <algorithm>
#include <cctype>
#include <climits>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_FAILURE_USERMSG
#include "third_party/stb/stb_image.h"

static std::string lowerExt(const std::string& path) {
    size_t slash=path.find_last_of("\\/");
    size_t dot=path.find_last_of('.');
    if (dot==std::string::npos || (slash!=std::string::npos && dot<slash)) return "";
    std::string e=path.substr(dot+1);
    for (size_t i=0;i<e.size();++i) e[i]=(char)std::tolower((unsigned char)e[i]);
    return e;
}

bool decodeImageBytes(const std::vector<unsigned char>& bytes, const std::string& name,
                      bool flipY, MeshTexture& out, std::string* err) {
    out.name=name; out.flipY=flipY; out.width=0; out.height=0; out.rgba.clear();
    if (bytes.empty() || bytes.size()>INT_MAX) {
        if (err) *err="贴图数据为空或过大";
        return false;
    }
    int w=0,h=0,c=0;
    stbi_uc* px=stbi_load_from_memory(bytes.data(),(int)bytes.size(),&w,&h,&c,4);
    if (!px) {
        if (err) *err="图片解码失败: "+name+" - "+stbi_failure_reason();
        return false;
    }
    out.width=w; out.height=h;
    out.rgba.assign(px,px+(size_t)w*h*4);
    stbi_image_free(px);
    return true;
}

bool loadTextureFile(const std::string& path, bool flipY, MeshTexture& out, std::string* err) {
    std::vector<unsigned char> bytes;
    std::ifstream f=openMeshFile(path,std::ios::binary);
    if (!f) { if(err) *err="无法打开贴图: "+path; return false; }
    f.seekg(0,std::ios::end); std::streamoff n=f.tellg(); f.seekg(0,std::ios::beg);
    if (n<=0) { if(err) *err="贴图文件为空: "+path; return false; }
    bytes.resize((size_t)n);
    f.read((char*)bytes.data(),n);
    if (!f) { if(err) *err="读取贴图失败: "+path; return false; }
    return decodeImageBytes(bytes,path,flipY,out,err);
}

bool applyTextureToMesh(Mesh& m, const MeshTexture& tex) {
    if (m.pos.empty() || tex.rgba.empty()) return false;
    if (!m.hasUV()) {
        Vec3 lo(1e30f,1e30f,1e30f), hi(-1e30f,-1e30f,-1e30f);
        for (size_t i=0;i<m.pos.size();++i) {
            lo.x=std::min(lo.x,m.pos[i].x); lo.y=std::min(lo.y,m.pos[i].y); lo.z=std::min(lo.z,m.pos[i].z);
            hi.x=std::max(hi.x,m.pos[i].x); hi.y=std::max(hi.y,m.pos[i].y); hi.z=std::max(hi.z,m.pos[i].z);
        }
        float dx=std::max(1e-6f,hi.x-lo.x), dz=std::max(1e-6f,hi.z-lo.z);
        m.uv.resize(m.pos.size());
        for (size_t i=0;i<m.pos.size();++i)
            m.uv[i]=Vec2((m.pos[i].x-lo.x)/dx,(m.pos[i].z-lo.z)/dz);
    }
    m.texId.assign(m.pos.size(),(int)m.textures.size());
    m.textures.push_back(tex);
    return true;
}

std::vector<std::string> supportedTextureExtensions() {
    return {"png","jpg","jpeg","bmp","tga","gif","psd","pic","pnm","ppm","pgm","hdr"};
}

bool isTexturePath(const std::string& path) {
    std::string e=lowerExt(path);
    const std::vector<std::string> exts=supportedTextureExtensions();
    return std::find(exts.begin(),exts.end(),e)!=exts.end();
}
