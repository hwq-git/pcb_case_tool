// glTF 2.0 / GLB 读写（内嵌极简 JSON 解析，无第三方依赖）
#include "mesh_formats.h"
#include "math3d.h"
#include "texture_io.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

// ---------- 极简 JSON ----------
struct JV {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type=Null;
    bool b=false;
    double num=0;
    std::string str;
    std::vector<JV> arr;
    std::map<std::string,JV> obj;
    const JV& get(const char* key) const {
        static const JV empty;
        if (type!=Obj) return empty;
        std::map<std::string,JV>::const_iterator it=obj.find(key);
        return it==obj.end()?empty:it->second;
    }
    bool has(const char* key) const {
        return type==Obj && obj.find(key)!=obj.end();
    }
    int asInt(int def=0) const { return type==Num?(int)num:def; }
    double asDouble(double def=0) const { return type==Num?num:def; }
    std::string asStr() const { return type==Str?str:std::string(); }
};

struct JP {
    const std::string& s;
    size_t i=0;
    explicit JP(const std::string& text):s(text) {}
    void ws() { while (i<s.size() && std::isspace((unsigned char)s[i])) ++i; }
    bool literal(const char* lit) {
        size_t n=std::strlen(lit);
        if (s.compare(i,n,lit)!=0) return false;
        i+=n; return true;
    }
    void utf8(unsigned cp, std::string& out) {
        if (cp<0x80) out.push_back((char)cp);
        else if (cp<0x800) { out.push_back((char)(0xC0|(cp>>6))); out.push_back((char)(0x80|(cp&0x3F))); }
        else { out.push_back((char)(0xE0|(cp>>12))); out.push_back((char)(0x80|((cp>>6)&0x3F))); out.push_back((char)(0x80|(cp&0x3F))); }
    }
    bool parseString(std::string& out) {
        ws();
        if (i>=s.size()||s[i]!='"') return false;
        ++i; out.clear();
        while (i<s.size()) {
            char c=s[i++];
            if (c=='"') return true;
            if (c!='\\') { out.push_back(c); continue; }
            if (i>=s.size()) return false;
            char e=s[i++];
            if (e=='"') out.push_back('"');
            else if (e=='\\') out.push_back('\\');
            else if (e=='/') out.push_back('/');
            else if (e=='b') out.push_back('\b');
            else if (e=='f') out.push_back('\f');
            else if (e=='n') out.push_back('\n');
            else if (e=='r') out.push_back('\r');
            else if (e=='t') out.push_back('\t');
            else if (e=='u' && i+4<=s.size()) {
                unsigned cp=(unsigned)std::strtoul(s.substr(i,4).c_str(),nullptr,16);
                i+=4; utf8(cp,out);
            } else return false;
        }
        return false;
    }
    bool parseValue(JV& v) {
        ws();
        if (i>=s.size()) return false;
        char c=s[i];
        if (c=='{') {
            ++i; v.type=JV::Obj;
            ws(); if (i<s.size()&&s[i]=='}') { ++i; return true; }
            while (i<s.size()) {
                std::string key;
                if (!parseString(key)) return false;
                ws(); if (i>=s.size()||s[i]!=':') return false; ++i;
                JV child; if (!parseValue(child)) return false;
                v.obj[key]=child;
                ws(); if (i<s.size()&&s[i]==',') { ++i; continue; }
                if (i<s.size()&&s[i]=='}') { ++i; return true; }
                return false;
            }
            return false;
        }
        if (c=='[') {
            ++i; v.type=JV::Arr;
            ws(); if (i<s.size()&&s[i]==']') { ++i; return true; }
            while (i<s.size()) {
                JV child; if (!parseValue(child)) return false;
                v.arr.push_back(child);
                ws(); if (i<s.size()&&s[i]==',') { ++i; continue; }
                if (i<s.size()&&s[i]==']') { ++i; return true; }
                return false;
            }
            return false;
        }
        if (c=='"') { v.type=JV::Str; return parseString(v.str); }
        if (literal("true"))  { v.type=JV::Bool; v.b=true;  return true; }
        if (literal("false")) { v.type=JV::Bool; v.b=false; return true; }
        if (literal("null"))  { v.type=JV::Null; return true; }
        char* end=nullptr;
        double d=std::strtod(s.c_str()+i,&end);
        if (end==s.c_str()+i) return false;
        v.type=JV::Num; v.num=d; i=(size_t)(end-s.c_str());
        return true;
    }
};

// ---------- base64 ----------
static const char* B64="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static std::string b64encode(const unsigned char* p, size_t n) {
    std::string out;
    for (size_t i=0;i<n;i+=3) {
        unsigned a=p[i], b=(i+1<n)?p[i+1]:0, c=(i+2<n)?p[i+2]:0;
        out.push_back(B64[a>>2]);
        out.push_back(B64[((a&3)<<4)|(b>>4)]);
        out.push_back(i+1<n?B64[((b&15)<<2)|(c>>6)]:'=');
        out.push_back(i+2<n?B64[c&63]:'=');
    }
    return out;
}
static bool b64decode(const std::string& s, std::vector<unsigned char>& out) {
    int vals[256]; std::memset(vals,-1,sizeof(vals));
    for (int i=0;i<64;++i) vals[(unsigned char)B64[i]]=i;
    int acc=0, bits=0;
    for (size_t i=0;i<s.size();++i) {
        unsigned char ch=(unsigned char)s[i];
        if (std::isspace(ch)||ch=='=') continue;
        if (vals[ch]<0) return false;
        acc=(acc<<6)|vals[ch]; bits+=6;
        if (bits>=8) { bits-=8; out.push_back((unsigned char)((acc>>bits)&0xFF)); }
    }
    return true;
}

static bool readAll(const std::string& path, std::vector<unsigned char>& data, std::string* err) {
    std::ifstream f=openMeshFile(path,std::ios::binary);
    if (!f) { if(err) *err="无法打开文件: "+path; return false; }
    f.seekg(0,std::ios::end); std::streamoff n=f.tellg(); f.seekg(0,std::ios::beg);
    if (n<=0) { if(err) *err="文件为空"; return false; }
    data.resize((size_t)n);
    f.read((char*)data.data(),n);
    if (!f) { if(err) *err="读取文件失败"; return false; }
    return true;
}
static uint32_t u32(const unsigned char* p) {
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static size_t compSize(int ct) {
    if (ct==5120||ct==5121) return 1;
    if (ct==5122||ct==5123) return 2;
    if (ct==5125||ct==5126) return 4;
    return 0;
}
static float compFloat(const unsigned char* p, int ct, bool normalize) {
    switch (ct) {
        case 5120: return (float)*(const signed char*)p/(normalize?127.0f:1.0f);
        case 5121: return (float)*(const unsigned char*)p/(normalize?255.0f:1.0f);
        case 5122: return (float)*(const short*)p/(normalize?32767.0f:1.0f);
        case 5123: return (float)*(const unsigned short*)p/(normalize?65535.0f:1.0f);
        case 5125: return (float)*(const unsigned int*)p;
        case 5126: return *(const float*)p;
        default: return 0.0f;
    }
}
static int compCount(const std::string& t) {
    if (t=="SCALAR") return 1;
    if (t=="VEC2") return 2;
    if (t=="VEC3") return 3;
    if (t=="VEC4") return 4;
    if (t=="MAT4") return 16;   // inverseBindMatrices
    return 0;
}
struct AccessorInfo { size_t base=0, stride=0, count=0, comp=0, ncomp=0; };
// 整数属性是否需要归一化，按 accessor.normalized 决定（UV / COLOR_0 / WEIGHTS_0 常用）。
static bool accessorNormalized(const JV& root, int idx, bool def=false) {
    if (idx<0) return def;
    const JV& accessors=root.get("accessors");
    if ((size_t)idx>=accessors.arr.size()) return def;
    const JV& v=accessors.arr[idx].get("normalized");
    return v.type==JV::Bool?v.b:def;
}
static bool accessorInfoFrom(const JV& root, const JV& a, AccessorInfo& ai, std::string* err) {
    int bv=a.get("bufferView").asInt(-1);
    const JV& views=root.get("bufferViews");
    if (bv<0 || (size_t)bv>=views.arr.size()) return false;
    ai.comp=(size_t)compSize(a.get("componentType").asInt(5126));
    ai.ncomp=(size_t)compCount(a.get("type").asStr());
    if (!ai.comp||!ai.ncomp) return false;
    ai.count=(size_t)std::max(0,a.get("count").asInt(0));
    const JV& view=views.arr[bv];
    ai.base=(size_t)std::max(0,view.get("byteOffset").asInt(0))
           +(size_t)std::max(0,a.get("byteOffset").asInt(0));
    ai.stride=(size_t)std::max(0,view.get("byteStride").asInt(0));
    if (!ai.stride) ai.stride=ai.comp*ai.ncomp;
    if (!ai.count) { if(err) *err="glTF accessor count 为 0"; return false; }
    return true;
}
static bool accessorInfo(const JV& root, int idx, AccessorInfo& ai, std::string* err) {
    const JV& accessors=root.get("accessors");
    if (idx<0 || (size_t)idx>=accessors.arr.size()) return false;
    return accessorInfoFrom(root, accessors.arr[idx], ai, err);
}
// 读取 accessor 的所有分量；按 glTF 规范应用 sparse 覆盖（tinygltf 也做这一步）。
static bool readComponents(const JV& root, const std::vector<unsigned char>& bin,
                           const JV& a, bool normalize, std::vector<float>& out,
                           std::string* err) {
    AccessorInfo ai;
    if (!accessorInfoFrom(root, a, ai, err)) return false;
    if (ai.base + ai.stride*(ai.count-1) + ai.comp*ai.ncomp > bin.size()) {
        if(err) *err="glTF 顶点数据越界";
        return false;
    }
    int ct=a.get("componentType").asInt(5126);
    out.assign(ai.count*ai.ncomp,0.0f);
    for (size_t i=0;i<ai.count;++i) {
        const unsigned char* p=bin.data()+ai.base+i*ai.stride;
        for (size_t c=0;c<ai.ncomp;++c)
            out[i*ai.ncomp+c]=compFloat(p+c*ai.comp,ct,normalize);
    }
    const JV& sp=a.get("sparse");
    if (sp.type!=JV::Obj) return true;
    size_t sc=(size_t)std::max(0,sp.get("count").asInt(0));
    if (!sc) return true;
    const JV& si=sp.get("indices");
    const JV& sv=sp.get("values");
    JV idxDesc=si, valDesc=sv;
    idxDesc.obj["count"]=JV(); idxDesc.obj["count"].type=JV::Num; idxDesc.obj["count"].num=(double)sc;
    idxDesc.obj["type"]=JV();  idxDesc.obj["type"].type=JV::Str;  idxDesc.obj["type"].str="SCALAR";
    valDesc.obj["count"]=JV(); valDesc.obj["count"].type=JV::Num; valDesc.obj["count"].num=(double)sc;
    valDesc.obj["type"]=JV();  valDesc.obj["type"].type=JV::Str;  valDesc.obj["type"].str=a.get("type").asStr();
    std::vector<float> sidx, sval;
    if (!readComponents(root,bin,idxDesc,false,sidx,err) ||
        !readComponents(root,bin,valDesc,normalize,sval,err)) return false;
    if (sidx.size()<sc || sval.size()<sc*ai.ncomp) {
        if(err) *err="glTF sparse 数据越界";
        return false;
    }
    for (size_t k=0;k<sc;++k) {
        size_t dst=(size_t)sidx[k];
        if (dst>=ai.count) { if(err) *err="glTF sparse 索引越界"; return false; }
        for (size_t c=0;c<ai.ncomp;++c) out[dst*ai.ncomp+c]=sval[k*ai.ncomp+c];
    }
    return true;
}
static bool readVec3Accessor(const JV& root, const std::vector<unsigned char>& bin,
                             int idx, std::vector<Vec3>& out, bool normalize, std::string* err) {
    const JV& accessors=root.get("accessors");
    if (idx<0 || (size_t)idx>=accessors.arr.size()) return false;
    const JV& a=accessors.arr[idx];
    std::vector<float> f;
    if (!readComponents(root,bin,a,normalize,f,err)) return false;
    size_t nc=compCount(a.get("type").asStr());
    if (nc!=3 && nc!=4) { if(err) *err="glTF 属性必须是 VEC3/VEC4"; return false; }
    out.resize(f.size()/nc);
    for (size_t i=0;i<out.size();++i)
        out[i]=Vec3(f[i*nc],f[i*nc+1],f[i*nc+2]);
    return true;
}
static bool readIndexAccessor(const JV& root, const std::vector<unsigned char>& bin,
                              int idx, std::vector<uint32_t>& out, std::string* err) {
    const JV& accessors=root.get("accessors");
    if (idx<0 || (size_t)idx>=accessors.arr.size()) return false;
    std::vector<float> f;
    if (!readComponents(root,bin,accessors.arr[idx],false,f,err)) return false;
    out.resize(f.size());
    for (size_t i=0;i<f.size();++i) out[i]=(uint32_t)f[i];
    return true;
}
// 读取 TEXCOORD_n（VEC2），供基础色贴图采样
static bool readVec2Accessor(const JV& root, const std::vector<unsigned char>& bin,
                             int idx, std::vector<Vec2>& out, bool normalize, std::string* err) {
    const JV& accessors=root.get("accessors");
    if (idx<0 || (size_t)idx>=accessors.arr.size()) return false;
    const JV& a=accessors.arr[idx];
    if (a.get("type").asStr()!="VEC2") { if(err) *err="glTF TEXCOORD 必须是 VEC2"; return false; }
    std::vector<float> f;
    if (!readComponents(root,bin,a,normalize,f,err)) return false;
    out.resize(f.size()/2);
    for (size_t i=0;i<out.size();++i) out[i]=Vec2(f[i*2],f[i*2+1]);
    return true;
}
// 读取 VEC4 属性（JOINTS_0 / WEIGHTS_0），输出按 4 个分量展平
static bool readVec4Accessor(const JV& root, const std::vector<unsigned char>& bin,
                             int idx, std::vector<float>& out, bool normalize, std::string* err) {
    const JV& accessors=root.get("accessors");
    if (idx<0 || (size_t)idx>=accessors.arr.size()) return false;
    const JV& a=accessors.arr[idx];
    if (a.get("type").asStr()!="VEC4") { if(err) *err="glTF JOINTS_0/WEIGHTS_0 必须是 VEC4"; return false; }
    std::vector<float> f;
    if (!readComponents(root,bin,a,normalize,f,err)) return false;
    out = f;
    return true;
}
// glTF MAT4 是列主序 16 个 float，与 Mat4::m 布局一致
static bool readMat4Accessor(const JV& root, const std::vector<unsigned char>& bin,
                             int idx, std::vector<Mat4>& out, std::string* err) {
    const JV& accessors=root.get("accessors");
    if (idx<0 || (size_t)idx>=accessors.arr.size()) return false;
    const JV& a=accessors.arr[idx];
    if (a.get("type").asStr()!="MAT4") { if(err) *err="glTF inverseBindMatrices 必须是 MAT4"; return false; }
    std::vector<float> f;
    if (!readComponents(root,bin,a,false,f,err)) return false;
    out.resize(f.size()/16);
    for (size_t i=0;i<out.size();++i)
        for (int k=0;k<16;++k) out[i].m[k]=f[i*16+k];
    return true;
}

static Vec3 applyMat4(const Mat4& m, const Vec3& p) {
    return Vec3(m.m[0]*p.x+m.m[4]*p.y+m.m[8]*p.z+m.m[12],
                m.m[1]*p.x+m.m[5]*p.y+m.m[9]*p.z+m.m[13],
                m.m[2]*p.x+m.m[6]*p.y+m.m[10]*p.z+m.m[14]);
}
// 法线只取左上 3x3：带平移的节点矩阵不能整体作用在方向上
static Vec3 applyDir(const Mat4& m, const Vec3& p) {
    return Vec3(m.m[0]*p.x+m.m[4]*p.y+m.m[8]*p.z,
                m.m[1]*p.x+m.m[5]*p.y+m.m[9]*p.z,
                m.m[2]*p.x+m.m[6]*p.y+m.m[10]*p.z);
}
struct SkinData { std::vector<Mat4> joint; };   // joint[i] = 关节世界矩阵 * IBM[i]

static Mat4 nodeMatrix(const JV& node);   // 定义在下方，先声明给 buildNodeWorld
static void buildNodeWorld(const JV& nodes, int idx, const Mat4& parent,
                           std::vector<Mat4>& world, int depth) {
    if (depth>32 || idx<0 || (size_t)idx>=nodes.arr.size()) return;
    const JV& n=nodes.arr[idx];
    Mat4 w=parent*nodeMatrix(n);
    world[idx]=w;
    const JV& children=n.get("children");
    for (size_t i=0;i<children.arr.size();++i)
        buildNodeWorld(nodes,children.arr[i].asInt(-1),w,world,depth+1);
}
static std::vector<SkinData> buildSkins(const JV& root, const std::vector<unsigned char>& bin,
                                        const std::vector<Mat4>& nodeWorld, std::string* err) {
    std::vector<SkinData> skins;
    const std::vector<JV>& arr=root.get("skins").arr;
    for (size_t s=0;s<arr.size();++s) {
        SkinData sd;
        int ibmIdx=arr[s].get("inverseBindMatrices").asInt(-1);
        std::vector<Mat4> ibm;
        if (ibmIdx>=0 && readMat4Accessor(root,bin,ibmIdx,ibm,err)) {
            // 有 IBM 才做绑定矩阵变换；缺失时按单位矩阵处理
        } else if (ibmIdx>=0) {
            ibm.clear();
        }
        const std::vector<JV>& joints=arr[s].get("joints").arr;
        for (size_t j=0;j<joints.size();++j) {
            int node=joints[j].asInt(-1);
            Mat4 jw=(node>=0 && (size_t)node<nodeWorld.size())?nodeWorld[node]:Mat4();
            sd.joint.push_back(jw * (j<ibm.size()?ibm[j]:Mat4()));
        }
        skins.push_back(sd);
    }
    return skins;
}
static Mat4 nodeMatrix(const JV& node) {
    const JV& mat=node.get("matrix");
    Mat4 m;
    if (mat.arr.size()==16) {
        for (int i=0;i<16;++i) m.m[i]=(float)mat.arr[i].asDouble();
        return m;
    }
    const std::vector<JV>& t=node.get("translation").arr;
    const std::vector<JV>& s=node.get("scale").arr;
    const std::vector<JV>& q=node.get("rotation").arr;
    float tx=t.size()>0?(float)t[0].asDouble():0;
    float ty=t.size()>1?(float)t[1].asDouble():0;
    float tz=t.size()>2?(float)t[2].asDouble():0;
    float sx=s.size()>0?(float)s[0].asDouble():1;
    float sy=s.size()>1?(float)s[1].asDouble():1;
    float sz=s.size()>2?(float)s[2].asDouble():1;
    Mat4 R;
    if (q.size()==4) {
        float x=(float)q[0].asDouble(),y=(float)q[1].asDouble(),z=(float)q[2].asDouble(),w=(float)q[3].asDouble();
        R.m[0]=1-2*(y*y+z*z); R.m[1]=2*(x*y+z*w);     R.m[2]=2*(x*z-y*w);
        R.m[4]=2*(x*y-z*w);   R.m[5]=1-2*(x*x+z*z);   R.m[6]=2*(y*z+x*w);
        R.m[8]=2*(x*z+y*w);   R.m[9]=2*(y*z-x*w);     R.m[10]=1-2*(x*x+y*y);
    }
    return Mat4::translate(tx,ty,tz)*R*Mat4::scale(sx,sy,sz);
}

// ---------- 贴图 ----------
struct GltfMaterial {
    int baseTex=-1;                 // 对应 images 下标，-1 表示无基础色贴图
    Vec3 factor;                    // baseColorFactor，作为贴图调制色
    GltfMaterial() : factor(1,1,1) {}
};
struct GltfTextureInfo {
    std::vector<MeshTexture> images;  // 下标与 glTF images 一致，解码失败的为空
    std::vector<GltfMaterial> mats;   // 下标与 glTF materials 一致
};

static std::string dirOf(const std::string& path) {
    size_t slash=path.find_last_of("\\/");
    return slash==std::string::npos?"":path.substr(0,slash+1);
}
// glTF 外部 uri 使用百分号编码（空格 / 中文路径常见），拼接路径前先还原为 UTF-8。
static std::string uriDecode(const std::string& s) {
    std::string out;
    for (size_t i=0;i<s.size();++i) {
        if (s[i]=='%' && i+2<s.size()) {
            auto hex=[](char c)->int {
                if (c>='0'&&c<='9') return c-'0';
                if (c>='a'&&c<='f') return c-'a'+10;
                if (c>='A'&&c<='F') return c-'A'+10;
                return -1;
            };
            int a=hex(s[i+1]), b=hex(s[i+2]);
            if (a>=0 && b>=0) { out.push_back((char)((a<<4)|b)); i+=2; continue; }
        }
        out.push_back(s[i]);
    }
    return out;
}

// 取 image 的原始字节：外部 uri / data URI / GLB bufferView
static bool gltfImageBytes(const JV& root, const std::vector<unsigned char>& bin,
                           const std::string& modelPath, const JV& img,
                           std::vector<unsigned char>& bytes, std::string& name) {
    std::string uri=img.get("uri").asStr();
    if (!uri.empty()) {
        name=uri;
        if (uri.compare(0,5,"data:")==0) {
            size_t comma=uri.find(',');
            if (comma==std::string::npos || uri.substr(5,comma-5).find("base64")==std::string::npos)
                return false;
            return b64decode(uri.substr(comma+1),bytes);
        }
        return readAll(dirOf(modelPath)+uriDecode(uri),bytes,nullptr);
    }
    int bv=img.get("bufferView").asInt(-1);
    const std::vector<JV>& views=root.get("bufferViews").arr;
    if (bv<0 || (size_t)bv>=views.size()) return false;
    size_t off=(size_t)std::max(0,views[bv].get("byteOffset").asInt(0));
    size_t len=(size_t)std::max(0,views[bv].get("byteLength").asInt(0));
    if (!len || off+len>bin.size()) return false;
    bytes.assign(bin.begin()+off,bin.begin()+off+len);
    name=img.get("name").asStr();
    if (name.empty()) { char buf[32]; std::snprintf(buf,sizeof(buf),"image%d",bv); name=buf; }
    return true;
}

static int gltfTextureImage(const JV& root, int texIdx) {
    const std::vector<JV>& texs=root.get("textures").arr;
    if (texIdx<0 || (size_t)texIdx>=texs.size()) return -1;
    return texs[texIdx].get("source").asInt(-1);
}

static GltfTextureInfo buildGltfTextureInfo(const JV& root, const std::vector<unsigned char>& bin,
                                            const std::string& modelPath) {
    GltfTextureInfo info;
    const std::vector<JV>& imgs=root.get("images").arr;
    info.images.resize(imgs.size());
    for (size_t i=0;i<imgs.size();++i) {
        std::vector<unsigned char> bytes; std::string name;
        if (!gltfImageBytes(root,bin,modelPath,imgs[i],bytes,name)) continue;
        std::string err;
        // glTF 的 UV 原点就是图片左上角；stb 解码后首行即顶行，直接上传后
        // v=0 正好取到顶行，不能再翻转 V（翻转会把贴图上下颠倒）。
        if (!decodeImageBytes(bytes,name,false,info.images[i],&err))
            std::fprintf(stderr,"[glTF 贴图] image %zu: %s\n",i,err.c_str());
    }
    const std::vector<JV>& mats=root.get("materials").arr;
    info.mats.resize(mats.size());
    for (size_t i=0;i<mats.size();++i) {
        const JV& pbr=mats[i].get("pbrMetallicRoughness");
        int ti=pbr.get("baseColorTexture").get("index").asInt(-1);
        int image=gltfTextureImage(root,ti);
        if (image>=0 && (size_t)image<info.images.size() && !info.images[image].rgba.empty())
            info.mats[i].baseTex=image;
        const std::vector<JV>& bc=pbr.get("baseColorFactor").arr;
        if (bc.size()>=3)
            info.mats[i].factor=Vec3((float)bc[0].asDouble(),(float)bc[1].asDouble(),(float)bc[2].asDouble());
    }
    return info;
}

static void loadMeshPrimitives(const JV& root, const std::vector<unsigned char>& bin,
                               int meshIdx, const Mat4& transform,
                               const std::vector<SkinData>* skins, int skinIdx,
                               const GltfTextureInfo* texInfo,
                               Mesh& out, std::string* err) {
    const JV& meshes=root.get("meshes");
    if (meshIdx<0||(size_t)meshIdx>=meshes.arr.size()) return;
    const JV& prims=meshes.arr[meshIdx].get("primitives");
    for (size_t pi=0;pi<prims.arr.size();++pi) {
        const JV& prim=prims.arr[pi];
        int mode=prim.get("mode").asInt(4);
        if (mode!=4 && mode!=5 && mode!=6) continue;  // TRIANGLES / STRIP / FAN
        int posIdx=prim.get("attributes").get("POSITION").asInt(-1);
        std::vector<Vec3> pos,nor,col;
        std::vector<uint32_t> ids;
        if (!readVec3Accessor(root,bin,posIdx,pos,false,err)) continue;
        int norIdx=prim.get("attributes").get("NORMAL").asInt(-1);
        bool hasNor=norIdx>=0 && readVec3Accessor(root,bin,norIdx,nor,false,nullptr)
                    && nor.size()==pos.size();
        int colIdx=prim.get("attributes").get("COLOR_0").asInt(-1);
        bool hasCol=colIdx>=0
                    && readVec3Accessor(root,bin,colIdx,col,accessorNormalized(root,colIdx,true),nullptr)
                    && col.size()==pos.size();
        int idxIdx=prim.get("indices").asInt(-1);
        if (idxIdx>=0) {
            if (!readIndexAccessor(root,bin,idxIdx,ids,err)) continue;
        } else {
            ids.resize(pos.size());
            for (size_t k=0;k<ids.size();++k) ids[k]=(uint32_t)k;
        }
        // tinygltf 也支持的两种三角形拓扑：STRIP 交替绕序，FAN 固定首点
        if (mode==5 || mode==6) {
            std::vector<uint32_t> tri;
            tri.reserve(ids.size()>2 ? (ids.size()-2)*3 : 0);
            for (size_t k=2;k<ids.size();++k) {
                if (mode==5) {
                    if (k%2) { tri.push_back(ids[k-1]); tri.push_back(ids[k-2]); tri.push_back(ids[k]); }
                    else     { tri.push_back(ids[k-2]); tri.push_back(ids[k-1]); tri.push_back(ids[k]); }
                } else {
                    tri.push_back(ids[0]); tri.push_back(ids[k-1]); tri.push_back(ids[k]);
                }
            }
            ids.swap(tri);
        }
        // 材质基础色：有贴图时作为调制色，无贴图时作为整片颜色。
        int matIdx=prim.get("material").asInt(-1);
        Vec3 baseFactor(1,1,1);
        if (texInfo && matIdx>=0 && (size_t)matIdx<texInfo->mats.size())
            baseFactor=texInfo->mats[matIdx].factor;
        // glTF 规定 baseColorFactor 调制顶点色；无 COLOR_0 时它直接作为整片颜色。
        if (!hasCol) { col.assign(pos.size(),Vec3(1,1,1)); hasCol=true; }
        for (size_t k=0;k<col.size();++k)
            col[k]=Vec3(col[k].x*baseFactor.x,col[k].y*baseFactor.y,col[k].z*baseFactor.z);
        // TEXCOORD_0 + baseColorTexture -> 逐顶点 UV / 贴图索引
        int uvIdx=prim.get("attributes").get("TEXCOORD_0").asInt(-1);
        std::vector<Vec2> uvs;
        bool hasUV=texInfo && readVec2Accessor(root,bin,uvIdx,uvs,
                       accessorNormalized(root,uvIdx,false),nullptr)
                    && uvs.size()==pos.size();
        int imageId=(texInfo && matIdx>=0 && (size_t)matIdx<texInfo->mats.size())
                    ? texInfo->mats[matIdx].baseTex : -1;
        bool useTex=hasUV && imageId>=0 && (size_t)imageId<texInfo->images.size()
                    && !texInfo->images[imageId].rgba.empty();
        // 蒙皮：在 CPU 上按静止姿态把 JOINTS_0 / WEIGHTS_0 应用到绑定空间顶点。
        // joint 矩阵 = 关节世界矩阵 × inverseBindMatrix，已含网格节点的世界变换，
        // 因此蒙皮网格不再重复施加节点自身 transform（否则模型被额外放大/平移）。
        std::vector<float> jointF, weightF;
        bool useSkin=skins && skinIdx>=0 && (size_t)skinIdx<skins->size()
                     && !(*skins)[skinIdx].joint.empty();
        if (useSkin) {
            int ji=prim.get("attributes").get("JOINTS_0").asInt(-1);
            int wi=prim.get("attributes").get("WEIGHTS_0").asInt(-1);
            useSkin=ji>=0 && wi>=0
                    && readVec4Accessor(root,bin,ji,jointF,accessorNormalized(root,ji,false),err)
                    && readVec4Accessor(root,bin,wi,weightF,accessorNormalized(root,wi,true),err)
                    && jointF.size()==pos.size()*4 && weightF.size()==pos.size()*4;
        }
        if (useSkin) {
            const std::vector<Mat4>& jm=(*skins)[skinIdx].joint;
            for (size_t k=0;k<pos.size();++k) {
                Vec3 p(0,0,0), n(0,0,0);
                float wsum=0.0f;
                for (int c=0;c<4;++c) {
                    float w=weightF[k*4+c];
                    size_t jn=(size_t)jointF[k*4+c];
                    if (w==0.0f || jn>=jm.size()) continue;
                    p = p + applyMat4(jm[jn],pos[k])*w;
                    if (hasNor) n = n + applyDir(jm[jn],nor[k])*w;
                    wsum += w;
                }
                if (std::fabs(wsum)>1e-8f) {
                    pos[k]=p/wsum;
                    if (hasNor) nor[k]=normalize(n/wsum);
                }
            }
        } else {
            for (size_t k=0;k<pos.size();++k) pos[k]=applyMat4(transform,pos[k]);
            if (hasNor) for (size_t k=0;k<nor.size();++k) nor[k]=normalize(applyDir(transform,nor[k]));
        }
        Mesh part;
        if (useTex) part.textures.push_back(texInfo->images[imageId]);
        for (size_t k=0;k+2<ids.size();k+=3) {
            if (ids[k]>=pos.size()||ids[k+1]>=pos.size()||ids[k+2]>=pos.size()) continue;
            uint32_t base=(uint32_t)part.pos.size();
            for (int j=0;j<3;++j) {
                uint32_t id=ids[k+j];
                part.pos.push_back(pos[id]);
                part.nor.push_back(hasNor?nor[id]:normalize(cross(pos[ids[k+1]]-pos[ids[k]],
                                                                  pos[ids[k+2]]-pos[ids[k]])));
                if (hasCol) part.col.push_back(col[id]);
                if (useTex) { part.uv.push_back(uvs[id]); part.texId.push_back(0); }
            }
            part.idx.push_back(base); part.idx.push_back(base+1); part.idx.push_back(base+2);
        }
        mergeMesh(out,part);
    }
}
static void visitNode(const JV& root, const std::vector<unsigned char>& bin,
                      int nodeIdx, const Mat4& parent,
                      const std::vector<SkinData>* skins, const GltfTextureInfo* texInfo,
                      Mesh& out, int depth, std::string* err) {
    if (depth>32) return;
    const JV& nodes=root.get("nodes");
    if (nodeIdx<0||(size_t)nodeIdx>=nodes.arr.size()) return;
    const JV& n=nodes.arr[nodeIdx];
    Mat4 world=parent*nodeMatrix(n);
    loadMeshPrimitives(root,bin,n.get("mesh").asInt(-1),world,skins,n.get("skin").asInt(-1),
                       texInfo,out,err);
    const JV& children=n.get("children");
    for (size_t i=0;i<children.arr.size();++i)
        visitNode(root,bin,children.arr[i].asInt(-1),world,skins,texInfo,out,depth+1,err);
}

} // namespace

bool loadGLTF(const std::string& path, Mesh& out, std::string* err) {
    out.clear();
    std::vector<unsigned char> raw;
    if (!readAll(path,raw,err)) return false;
    std::string json;
    std::vector<unsigned char> bin;
    bool isGLB=raw.size()>=12 && u32(raw.data())==0x46546C67;
    if (isGLB) {
        if (u32(raw.data()+4)!=2) { if(err) *err="仅支持 glTF 2.0 GLB"; return false; }
        size_t at=12;
        while (at+8<=raw.size()) {
            uint32_t len=u32(raw.data()+at), type=u32(raw.data()+at+4);
            at+=8;
            if (at+len>raw.size()) break;
            if (type==0x4E4F534A) json.assign((const char*)raw.data()+at,len);
            else if (type==0x004E4942) bin.assign(raw.data()+at,raw.data()+at+len);
            at+=len;
        }
    } else {
        json.assign((const char*)raw.data(),raw.size());
    }
    JV root; JP parser(json);
    if (!parser.parseValue(root)||root.type!=JV::Obj) {
        if(err) *err="glTF JSON 解析失败";
        return false;
    }
    if (root.get("asset").get("version").asStr()!="2.0") {
        if(err) *err="仅支持 glTF 2.0";
        return false;
    }
    if (bin.empty()) {
        const JV& buffers=root.get("buffers");
        if (!buffers.arr.empty()) {
            const JV& b=buffers.arr[0];
            std::string uri=b.get("uri").asStr();
            const std::string prefix="data:application/octet-stream;base64,";
            if (uri.compare(0,prefix.size(),prefix)==0) {
                if (!b64decode(uri.substr(prefix.size()),bin)) {
                    if(err) *err="glTF data URI 解码失败";
                    return false;
                }
            } else if (!uri.empty()) {
                size_t slash=path.find_last_of("\\/");
                std::string dir=(slash==std::string::npos)?"":path.substr(0,slash+1);
                if (!readAll(dir+uriDecode(uri),bin,err)) return false;
            }
        }
    }
    Mat4 identity;
    // 每个节点的完整世界矩阵：关节矩阵要用，不能只看网格节点自身
    const JV& nodes=root.get("nodes");
    std::vector<bool> isChild(nodes.arr.size(),false);
    for (size_t i=0;i<nodes.arr.size();++i) {
        const std::vector<JV>& ch=nodes.arr[i].get("children").arr;
        for (size_t j=0;j<ch.size();++j) {
            int c=ch[j].asInt(-1);
            if (c>=0 && (size_t)c<isChild.size()) isChild[c]=true;
        }
    }
    std::vector<Mat4> nodeWorld(nodes.arr.size());
    for (size_t i=0;i<nodes.arr.size();++i)
        if (!isChild[i]) buildNodeWorld(nodes,(int)i,identity,nodeWorld,0);
    std::vector<SkinData> skins=buildSkins(root,bin,nodeWorld,err);
    GltfTextureInfo texInfo=buildGltfTextureInfo(root,bin,path);

    const JV& scenes=root.get("scenes");
    if (!scenes.arr.empty()) {
        int si=root.get("scene").asInt(0);
        if (si<0||(size_t)si>=scenes.arr.size()) si=0;
        const JV& ns=scenes.arr[si].get("nodes");
        for (size_t i=0;i<ns.arr.size();++i)
            visitNode(root,bin,ns.arr[i].asInt(-1),identity,&skins,&texInfo,out,0,err);
    } else {
        for (size_t i=0;i<nodes.arr.size();++i)
            visitNode(root,bin,(int)i,identity,&skins,&texInfo,out,0,err);
    }
    if (out.idx.empty()) { if(err) *err="glTF 没有可读取的三角形"; return false; }
    out.name=isGLB?"GLB":"glTF";
    return true;
}

// ---------- 导出 ----------
static void appendBytes(std::vector<unsigned char>& dst, const void* src, size_t n) {
    const unsigned char* p=(const unsigned char*)src;
    dst.insert(dst.end(),p,p+n);
}
static std::string gltfJson(const Mesh& m, size_t vCount, size_t posOff, size_t norOff,
                            size_t colOff, size_t idxOff, size_t binSize, bool withColor) {
    Vec3 lo(1e30f,1e30f,1e30f), hi(-1e30f,-1e30f,-1e30f);
    for (size_t i=0;i<m.pos.size();++i) {
        lo.x=std::min(lo.x,m.pos[i].x); lo.y=std::min(lo.y,m.pos[i].y); lo.z=std::min(lo.z,m.pos[i].z);
        hi.x=std::max(hi.x,m.pos[i].x); hi.y=std::max(hi.y,m.pos[i].y); hi.z=std::max(hi.z,m.pos[i].z);
    }
    std::ostringstream o;
    o << std::setprecision(9);
    o << "{\"asset\":{\"version\":\"2.0\",\"generator\":\"PCB Case Tool\"},"
      << "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"mesh\":0}],"
      << "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1";
    if (withColor) o << ",\"COLOR_0\":2";
    o << "},\"indices\":" << (withColor?3:2) << ",\"material\":0}]}],"
      << "\"materials\":[{\"doubleSided\":true,\"pbrMetallicRoughness\":{"
      << "\"baseColorFactor\":[1,1,1,1],\"metallicFactor\":0,\"roughnessFactor\":0.85}}],"
      << "\"buffers\":[{\"byteLength\":" << binSize << "}],"
      << "\"bufferViews\":["
      << "{\"buffer\":0,\"byteOffset\":" << posOff << ",\"byteLength\":" << vCount*12 << ",\"target\":34962},"
      << "{\"buffer\":0,\"byteOffset\":" << norOff << ",\"byteLength\":" << vCount*12 << ",\"target\":34962}";
    if (withColor)
        o << ",{\"buffer\":0,\"byteOffset\":" << colOff << ",\"byteLength\":" << vCount*12 << ",\"target\":34962}";
    o << ",{\"buffer\":0,\"byteOffset\":" << idxOff << ",\"byteLength\":" << m.idx.size()*4
      << ",\"target\":34963}],"
      << "\"accessors\":["
      << "{\"bufferView\":0,\"componentType\":5126,\"count\":" << vCount
      << ",\"type\":\"VEC3\",\"min\":[" << lo.x << ',' << lo.y << ',' << lo.z << "]"
      << ",\"max\":[" << hi.x << ',' << hi.y << ',' << hi.z << "]},"
      << "{\"bufferView\":1,\"componentType\":5126,\"count\":" << vCount << ",\"type\":\"VEC3\"}";
    if (withColor)
        o << ",{\"bufferView\":2,\"componentType\":5126,\"count\":" << vCount << ",\"type\":\"VEC3\"}";
    o << ",{\"bufferView\":" << (withColor?3:2) << ",\"componentType\":5125,\"count\":"
      << m.idx.size() << ",\"type\":\"SCALAR\"}]}";
    return o.str();
}
static bool buildGLBBuffer(const Mesh& m, std::vector<unsigned char>& bin,
                           size_t& vCount, size_t& pOff, size_t& nOff, size_t& cOff, size_t& iOff,
                           bool withColor) {
    vCount=m.pos.size();
    pOff=bin.size();
    for (size_t i=0;i<m.pos.size();++i) appendBytes(bin,&m.pos[i],12);
    nOff=bin.size();
    for (size_t i=0;i<m.pos.size();++i) appendBytes(bin,&m.nor[i],12);
    if (withColor) {
        cOff=bin.size();
        for (size_t i=0;i<m.pos.size();++i) appendBytes(bin,&m.col[i],12);
    } else cOff=0;
    iOff=bin.size();
    for (size_t i=0;i<m.idx.size();++i) appendBytes(bin,&m.idx[i],4);
    return true;
}

bool saveGLB(const std::string& path, const Mesh& m, std::string* err) {
    if (m.pos.empty()||m.idx.size()%3!=0||m.nor.size()!=m.pos.size()) {
        if(err) *err="网格数据不完整，无法导出 GLB";
        return false;
    }
    bool withColor=m.hasColors();
    std::vector<unsigned char> bin;
    size_t vc=0,p=0,n=0,c=0,ix=0;
    buildGLBBuffer(m,bin,vc,p,n,c,ix,withColor);
    std::string json=gltfJson(m,vc,p,n,c,ix,bin.size(),withColor);
    while (json.size()%4) json.push_back(' ');
    while (bin.size()%4) bin.push_back(0);
    std::ofstream f=saveMeshFile(path,std::ios::binary);
    if (!f) { if(err) *err="无法写入: "+path; return false; }
    uint32_t total=12+8+(uint32_t)json.size()+8+(uint32_t)bin.size();
    uint32_t hdr[3]={0x46546C67,2,total};
    f.write((const char*)hdr,12);
    uint32_t jh[2]={(uint32_t)json.size(),0x4E4F534A};
    f.write((const char*)jh,8); f.write(json.data(),(std::streamsize)json.size());
    uint32_t bh[2]={(uint32_t)bin.size(),0x004E4942};
    f.write((const char*)bh,8); f.write((const char*)bin.data(),(std::streamsize)bin.size());
    if (!f.good()) { if(err) *err="写入 GLB 失败"; return false; }
    return true;
}

bool saveGLTF(const std::string& path, const Mesh& m, std::string* err) {
    if (m.pos.empty()||m.idx.size()%3!=0||m.nor.size()!=m.pos.size()) {
        if(err) *err="网格数据不完整，无法导出 glTF";
        return false;
    }
    bool withColor=m.hasColors();
    std::vector<unsigned char> bin;
    size_t vc=0,p=0,n=0,c=0,ix=0;
    buildGLBBuffer(m,bin,vc,p,n,c,ix,withColor);
    std::string json=gltfJson(m,vc,p,n,c,ix,bin.size(),withColor);
    // 把 buffers[0] 改写为内嵌 data URI
    const std::string needle="\"buffers\":[{\"byteLength\":";
    size_t at=json.find(needle);
    if (at==std::string::npos) { if(err) *err="glTF JSON 构造失败"; return false; }
    size_t lenStart=at+needle.size();
    size_t lenEnd=json.find('}',lenStart);
    std::string uri="data:application/octet-stream;base64,"+b64encode(bin.data(),bin.size());
    json.replace(at,lenEnd-at+1,
        "\"buffers\":[{\"byteLength\":"+std::to_string(bin.size())+",\"uri\":\""+uri+"\"}");
    std::ofstream f=saveMeshFile(path,std::ios::out|std::ios::binary);
    if (!f) { if(err) *err="无法写入: "+path; return false; }
    f.write(json.data(),(std::streamsize)json.size());
    if (!f.good()) { if(err) *err="写入 glTF 失败"; return false; }
    return true;
}
