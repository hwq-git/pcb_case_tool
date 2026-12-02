#include "mesh.h"
#include "texture_io.h"
#include "ext_common.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <limits>
#include <cmath>
#include <iomanip>
#include <cctype>
#include <map>
#include <set>
#include <array>
#include <unordered_map>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

// GLFW 拖放回调返回 UTF-8 路径；Windows 的窄字符 fopen/ifstream 按 ANSI(GBK) 解释，
// 含中文的路径会打不开。统一走宽字符路径，失败时回退窄路径（兼容 GBK 来源）。
std::ifstream openMeshFile(const std::string& path, std::ios_base::openmode mode) {
#ifdef _WIN32
    int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), (int)path.size(), NULL, 0);
    if (n > 0) {
        std::wstring w((size_t)n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, path.c_str(), (int)path.size(), &w[0], n);
        std::ifstream f(w.c_str(), mode);
        if (f) return f;
    }
#endif
    return std::ifstream(path, mode);
}

std::ofstream saveMeshFile(const std::string& path, std::ios_base::openmode mode) {
#ifdef _WIN32
    int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), (int)path.size(), NULL, 0);
    if (n > 0) {
        std::wstring w((size_t)n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, path.c_str(), (int)path.size(), &w[0], n);
        std::ofstream f(w.c_str(), mode);
        if (f) return f;
    }
#endif
    return std::ofstream(path, mode);
}

// 颜色分量归一到 0..1：OBJ 顶点色/MTL Kd 常见写法是 0..1，
// 也有建模工具写 0..255；按最大值自动判别，避免整片过曝。
static Vec3 normColor(float r, float g, float b) {
    float k = (std::max(r, std::max(g, b)) > 1.0f) ? 255.0f : 1.0f;
    r/=k; g/=k; b/=k;
    auto clamp01=[](float v){ return v<0.0f?0.0f:(v>1.0f?1.0f:v); };
    return Vec3(clamp01(r), clamp01(g), clamp01(b));
}

// ---------- 基本几何体 ----------
void Mesh::computeNormals() {
    nor.assign(pos.size(), Vec3(0,0,0));
    for (size_t i=0;i<idx.size();i+=3) {
        Vec3 a=pos[idx[i]], b=pos[idx[i+1]], c=pos[idx[i+2]];
        Vec3 n=cross(b-a, c-a);
        nor[idx[i]]+=n; nor[idx[i+1]]+=n; nor[idx[i+2]]+=n;
    }
    for (size_t i=0;i<nor.size();++i) nor[i]=normalize(nor[i]);
}

void Mesh::addBox(const Vec3& lo, const Vec3& hi) {
    // 6 个面，每面 4 个独立顶点（硬边法线）
    // 顶点顺序保证每个面的几何法线（右手定则）与声明法线一致，
    // 否则背面剔除会把朝外的面剔掉（曾导致 -Z 面整面消失）
    static const int fc[6][4] = {
        {3,2,1,0},{4,5,6,7},{0,4,7,3},{1,2,6,5},{3,7,6,2},{0,1,5,4}
    };
    static const Vec3 fn[6] = {
        Vec3(0,0,-1),Vec3(0,0,1),Vec3(-1,0,0),Vec3(1,0,0),Vec3(0,1,0),Vec3(0,-1,0)
    };
    Vec3 p[8] = {
        Vec3(lo.x,lo.y,lo.z), Vec3(hi.x,lo.y,lo.z),
        Vec3(hi.x,hi.y,lo.z), Vec3(lo.x,hi.y,lo.z),
        Vec3(lo.x,lo.y,hi.z), Vec3(hi.x,lo.y,hi.z),
        Vec3(hi.x,hi.y,hi.z), Vec3(lo.x,hi.y,hi.z)
    };
    uint32_t base = (uint32_t)pos.size();
    for (int f=0;f<6;++f) {
        for (int k=0;k<4;++k) { pos.push_back(p[fc[f][k]]); nor.push_back(fn[f]); }
        idx.push_back(base+f*4+0); idx.push_back(base+f*4+1); idx.push_back(base+f*4+2);
        idx.push_back(base+f*4+0); idx.push_back(base+f*4+2); idx.push_back(base+f*4+3);
    }
}

void Mesh::addCylinder(float cx, float cz, float r, float y0, float y1, int seg) {
    if (seg<6) seg=6;
    uint32_t base=(uint32_t)pos.size();
    // 侧面
    for (int i=0;i<=seg;++i) {
        float a = 2.0f*3.14159265f*i/seg;
        float nx=std::cos(a), nz=std::sin(a);
        Vec3 p(cx+r*nx, y0, cz+r*nz);
        pos.push_back(p); nor.push_back(Vec3(nx,0,nz));
        p.y=y1; pos.push_back(p); nor.push_back(Vec3(nx,0,nz));
    }
    for (int i=0;i<seg;++i) {
        uint32_t b=base+i*2;
        idx.push_back(b); idx.push_back(b+1); idx.push_back(b+3);
        idx.push_back(b); idx.push_back(b+3); idx.push_back(b+2);
    }
    // 顶盖 / 底盖
    uint32_t ctop=(uint32_t)pos.size();
    pos.push_back(Vec3(cx,y1,cz)); nor.push_back(Vec3(0,1,0));
    for (int i=0;i<=seg;++i) {
        float a=2.0f*3.14159265f*i/seg;
        pos.push_back(Vec3(cx+r*std::cos(a),y1,cz+r*std::sin(a))); nor.push_back(Vec3(0,1,0));
    }
    for (int i=0;i<seg;++i) { idx.push_back(ctop); idx.push_back(ctop+2+i); idx.push_back(ctop+1+i); }
    uint32_t cbot=(uint32_t)pos.size();
    pos.push_back(Vec3(cx,y0,cz)); nor.push_back(Vec3(0,-1,0));
    for (int i=0;i<=seg;++i) {
        float a=2.0f*3.14159265f*i/seg;
        pos.push_back(Vec3(cx+r*std::cos(a),y0,cz+r*std::sin(a))); nor.push_back(Vec3(0,-1,0));
    }
    for (int i=0;i<seg;++i) { idx.push_back(cbot); idx.push_back(cbot+1+i); idx.push_back(cbot+2+i); }
}

void Mesh::addTube(float cx, float cz, float rOut, float rIn, float y0, float y1, int seg) {
    if (seg<6) seg=6;
    uint32_t base=(uint32_t)pos.size();
    // 外侧 + 内侧
    for (int i=0;i<=seg;++i) {
        float a=2.0f*3.14159265f*i/seg;
        float nx=std::cos(a), nz=std::sin(a);
        pos.push_back(Vec3(cx+rOut*nx,y0,cz+rOut*nz)); nor.push_back(Vec3(nx,0,nz));
        pos.push_back(Vec3(cx+rOut*nx,y1,cz+rOut*nz)); nor.push_back(Vec3(nx,0,nz));
    }
    uint32_t ib=(uint32_t)pos.size();
    for (int i=0;i<=seg;++i) {
        float a=2.0f*3.14159265f*i/seg;
        float nx=std::cos(a), nz=std::sin(a);
        pos.push_back(Vec3(cx+rIn*nx,y0,cz+rIn*nz)); nor.push_back(Vec3(-nx,0,-nz));
        pos.push_back(Vec3(cx+rIn*nx,y1,cz+rIn*nz)); nor.push_back(Vec3(-nx,0,-nz));
    }
    for (int i=0;i<seg;++i) {
        uint32_t o=base+i*2, j=ib+i*2;
        // 外壁
        idx.push_back(o); idx.push_back(o+1); idx.push_back(o+3);
        idx.push_back(o); idx.push_back(o+3); idx.push_back(o+2);
        // 内壁（反向）
        idx.push_back(j); idx.push_back(j+3); idx.push_back(j+1);
        idx.push_back(j); idx.push_back(j+2); idx.push_back(j+3);
        // 顶环
        idx.push_back(o+1); idx.push_back(j+1); idx.push_back(j+3);
        idx.push_back(o+1); idx.push_back(j+3); idx.push_back(o+3);
        // 底环
        idx.push_back(o); idx.push_back(j+2); idx.push_back(j);
        idx.push_back(o); idx.push_back(o+2); idx.push_back(j+2);
    }
}

void Mesh::addEllipsoid(float cx, float cy, float cz, float rx, float ry, float rz, int segU, int segV) {
    if (segU < 6) segU = 6;
    if (segV < 4) segV = 4;
    rx = std::fabs(rx); ry = std::fabs(ry); rz = std::fabs(rz);
    if (rx < 0.01f) rx = 0.01f;
    if (ry < 0.01f) ry = 0.01f;
    if (rz < 0.01f) rz = 0.01f;
    const float PI = 3.14159265f;
    uint32_t base = (uint32_t)pos.size();
    // theta: 0(北极) -> PI(南极)；phi: 0 -> 2PI
    // 椭球法线 ∝ (dx/rx², dy/ry², dz/rz²)
    for (int v = 0; v <= segV; ++v) {
        float theta = PI * v / segV;
        float st = std::sin(theta), ct = std::cos(theta);
        for (int u = 0; u <= segU; ++u) {
            float phi = 2.0f * PI * u / segU;
            float sp = std::sin(phi), cp = std::cos(phi);
            pos.push_back(Vec3(cx + rx*st*cp, cy + ry*ct, cz + rz*st*sp));
            nor.push_back(normalize(Vec3(st*cp/rx, ct/ry, st*sp/rz)));
        }
    }
    // 赤道上 (a,b,c) 的几何法线朝径向外
    // 极点处整圈顶点重合，跳过退化的那一半三角形（避免零面积面被剔除）
    for (int v = 0; v < segV; ++v) {
        for (int u = 0; u < segU; ++u) {
            uint32_t a = base + (uint32_t)v*(segU+1) + u;
            uint32_t b = a + 1;
            uint32_t c = a + (segU+1);
            uint32_t d = c + 1;
            if (v > 0)        { idx.push_back(a); idx.push_back(b); idx.push_back(c); }
            if (v < segV - 1) { idx.push_back(b); idx.push_back(d); idx.push_back(c); }
        }
    }
}

void Mesh::addFrustum(const Vec3& lo, const Vec3& hi, float topScale) {
    // 顶点布局与 addBox 一致：0-3 下底，4-7 上底（上底绕中心收缩）
    static const int fc[6][4] = {
        {3,2,1,0},{4,5,6,7},{0,4,7,3},{1,2,6,5},{3,7,6,2},{0,1,5,4}
    };
    float s = std::max(0.01f, std::min(1.0f, topScale));
    float cx = (lo.x + hi.x) * 0.5f, cz = (lo.z + hi.z) * 0.5f;
    Vec3 p[8] = {
        Vec3(lo.x, lo.y, lo.z), Vec3(hi.x, lo.y, lo.z),
        Vec3(hi.x, lo.y, hi.z), Vec3(lo.x, lo.y, hi.z),
        Vec3(cx+(lo.x-cx)*s, hi.y, cz+(lo.z-cz)*s),
        Vec3(cx+(hi.x-cx)*s, hi.y, cz+(lo.z-cz)*s),
        Vec3(cx+(hi.x-cx)*s, hi.y, cz+(hi.z-cz)*s),
        Vec3(cx+(lo.x-cx)*s, hi.y, cz+(hi.z-cz)*s)
    };
    uint32_t base = (uint32_t)pos.size();
    for (int f = 0; f < 6; ++f) {
        Vec3 va = p[fc[f][0]], vb = p[fc[f][1]], vc = p[fc[f][2]];
        Vec3 n = cross(vb - va, vc - va);
        n = (length(n) > 1e-8f) ? normalize(n) : Vec3(0,1,0);
        for (int k = 0; k < 4; ++k) { pos.push_back(p[fc[f][k]]); nor.push_back(n); }
        idx.push_back(base+f*4+0); idx.push_back(base+f*4+1); idx.push_back(base+f*4+2);
        idx.push_back(base+f*4+0); idx.push_back(base+f*4+2); idx.push_back(base+f*4+3);
    }
}

void Mesh::addHexahedron(const Vec3 p[8], bool flip) {
    // 顶点顺序沿用 addBox，保证右手系下每个面朝外；若局部坐标映射到世界时
    // 交换了两个轴（反射），必须反转四边形方向，否则 GL_CULL_FACE 会剔掉整面墙。
    static const int fc[6][4] = {
        {3,2,1,0},{4,5,6,7},{0,4,7,3},{1,2,6,5},{3,7,6,2},{0,1,5,4}
    };
    uint32_t base = (uint32_t)pos.size();
    for (int f=0; f<6; ++f) {
        int o[4] = {fc[f][0],fc[f][1],fc[f][2],fc[f][3]};
        if (flip) std::swap(o[1], o[3]);
        Vec3 n = cross(p[o[1]]-p[o[0]], p[o[2]]-p[o[0]]);
        n = (length(n)>1e-9f) ? normalize(n) : Vec3(0,1,0);
        for (int k=0;k<4;++k) { pos.push_back(p[o[k]]); nor.push_back(n); }
        // 楔形退化的两端可能产生零面积三角形，直接跳过（不留坏面给自检/切片软件）
        for (int t=0;t<2;++t) {
            uint32_t a=base+f*4, b=a+1+t, c=a+2+t;
            Vec3 gn = cross(pos[b]-pos[a], pos[c]-pos[a]);
            if (length(gn) < 1e-9f) continue;
            idx.push_back(a); idx.push_back(b); idx.push_back(c);
        }
    }
}

void Mesh::translate(const Vec3& t) {
    for (size_t i=0;i<pos.size();++i) pos[i]+=t;
}

// ---------- 边界 ----------
void meshBounds(const Mesh& m, Vec3& lo, Vec3& hi) {
    const float INF=1e30f;
    lo=Vec3(INF,INF,INF); hi=Vec3(-INF,-INF,-INF);
    for (size_t i=0;i<m.pos.size();++i) {
        const Vec3& p=m.pos[i];
        lo.x=std::min(lo.x,p.x); lo.y=std::min(lo.y,p.y); lo.z=std::min(lo.z,p.z);
        hi.x=std::max(hi.x,p.x); hi.y=std::max(hi.y,p.y); hi.z=std::max(hi.z,p.z);
    }
    if (m.pos.empty()) { lo=Vec3(0,0,0); hi=Vec3(0,0,0); }
}

void mergeMesh(Mesh& dst, const Mesh& src) {
    uint32_t base=(uint32_t)dst.pos.size();
    // 只要有一方带颜色就给合并结果补颜色；缺色的一方填白，
    // 保证 pos/nor/col 三者长度始终一致（着色器按同一 stride 读取）。
    bool useCol = !dst.col.empty() || !src.col.empty();
    if (useCol) dst.col.resize(base, Vec3(1,1,1));
    dst.pos.insert(dst.pos.end(), src.pos.begin(), src.pos.end());
    dst.nor.insert(dst.nor.end(), src.nor.begin(), src.nor.end());
    for (size_t i=0;i<src.idx.size();++i) dst.idx.push_back(base+src.idx[i]);
    if (useCol) {
        dst.col.resize(dst.pos.size(), Vec3(1,1,1));
        size_t n=std::min(src.col.size(), src.pos.size());
        for (size_t i=0;i<n;++i) dst.col[base+i]=src.col[i];
    }
    // 贴图去重后重新映射索引：同一 glTF 的多个 primitive 常共用一张图。
    std::vector<int> texMap(src.textures.size());
    for (size_t i=0;i<src.textures.size();++i) {
        int found=-1;
        for (size_t j=0;j<dst.textures.size();++j) {
            const MeshTexture& a=dst.textures[j], &b=src.textures[i];
            if (a.name==b.name && a.width==b.width && a.height==b.height
                && a.flipY==b.flipY && a.rgba==b.rgba) { found=(int)j; break; }
        }
        if (found<0) { found=(int)dst.textures.size(); dst.textures.push_back(src.textures[i]); }
        texMap[i]=found;
    }
    bool useUV = !src.uv.empty() && src.uv.size()==src.pos.size();
    bool useTex = !src.texId.empty() && src.texId.size()==src.pos.size();
    if (useUV || useTex) {
        dst.uv.resize(base, Vec2(0,0));
        dst.texId.resize(base, -1);
        dst.uv.resize(dst.pos.size(), Vec2(0,0));
        dst.texId.resize(dst.pos.size(), -1);
        for (size_t i=0;i<src.pos.size();++i) {
            dst.uv[base+i]=useUV?src.uv[i]:Vec2(0,0);
            int id=useTex?src.texId[i]:-1;
            dst.texId[base+i]=(id>=0 && id<(int)texMap.size())?texMap[id]:-1;
        }
    }
}

// ---------- 网格拓扑辅助（供简化保边界 / 补洞使用） ----------
static uint64_t weldedKey(const Vec3& p, float eps) {
    int ix=(int)std::floor(p.x/eps), iy=(int)std::floor(p.y/eps), iz=(int)std::floor(p.z/eps);
    return ((uint64_t)(uint32_t)ix<<40) ^ ((uint64_t)(uint32_t)iy<<20) ^ (uint64_t)(uint32_t)iz;
}
static float weldEpsilon(const Mesh& m) {
    Vec3 lo,hi; meshBounds(m,lo,hi);
    Vec3 e=hi-lo;
    float maxDim=std::max(e.x,std::max(e.y,e.z));
    return std::max(1e-6f, maxDim*1e-6f);
}
static void weldVertices(const Mesh& m, float eps, std::vector<uint32_t>& wid, size_t& nWeld) {
    std::unordered_map<uint64_t,uint32_t> map;
    wid.resize(m.pos.size());
    nWeld=0;
    for (size_t i=0;i<m.pos.size();++i) {
        uint64_t k=weldedKey(m.pos[i],eps);
        std::unordered_map<uint64_t,uint32_t>::iterator it=map.find(k);
        if (it==map.end()) { wid[i]=(uint32_t)nWeld; map[k]=(uint32_t)nWeld++; }
        else wid[i]=it->second;
    }
}
// 开放边只被一个三角形使用；其端点视为边界顶点（MeshLab / meshoptimizer 的 border 概念）。
static void markBoundaryVertices(const Mesh& m, float eps, std::vector<char>& boundary) {
    std::vector<uint32_t> wid; size_t n=0;
    weldVertices(m,eps,wid,n);
    std::map<std::pair<uint32_t,uint32_t>,int> cnt;
    for (size_t i=0;i+2<m.idx.size();i+=3) {
        uint32_t v[3]={wid[m.idx[i]],wid[m.idx[i+1]],wid[m.idx[i+2]]};
        for (int k=0;k<3;++k) {
            uint32_t a=v[k], b=v[(k+1)%3];
            if (a==b) continue;
            if (a>b) std::swap(a,b);
            ++cnt[std::make_pair(a,b)];
        }
    }
    boundary.assign(m.pos.size(),0);
    std::vector<std::vector<uint32_t> > byWeld(n);
    for (size_t i=0;i<wid.size();++i) byWeld[wid[i]].push_back((uint32_t)i);
    for (std::map<std::pair<uint32_t,uint32_t>,int>::const_iterator it=cnt.begin();
         it!=cnt.end();++it) {
        if (it->second!=1) continue;
        const std::vector<uint32_t>& va=byWeld[it->first.first];
        const std::vector<uint32_t>& vb=byWeld[it->first.second];
        for (size_t k=0;k<va.size();++k) boundary[va[k]]=1;
        for (size_t k=0;k<vb.size();++k) boundary[vb[k]]=1;
    }
}

// 顶点聚类简化：把包围盒划成体素网格，同一体素内的顶点合并为一个（取平均位置）。
// 相比随机抽三角形，能保住整体轮廓，不会出现稀疏的"筛子"效果。
// 返回的网格重新计算平滑法线；不超过 maxTris 时原样返回。
Mesh simplifyMesh(const Mesh& src, size_t maxTris) {
    if (src.triCount() <= maxTris) return src;
    Vec3 lo,hi; meshBounds(src,lo,hi);
    Vec3 ext=hi-lo;
    float maxDim=std::max(ext.x,std::max(ext.y,ext.z));
    if (maxDim<1e-6f) return src;

    // 表面体素数约为 grid^2 量级，三角形约为其两倍
    int grid=(int)std::sqrt((double)maxTris/2.0);
    grid=std::max(8,std::min(256,grid));
    float cell=maxDim/(float)grid;
    float inv=1.0f/cell;
    // 开孔边缘 / 接缝顶点不能与内部顶点合并，否则安装孔会被拉平、轮廓会塌边。
    std::vector<char> boundary;
    markBoundaryVertices(src,weldEpsilon(src),boundary);

    // 体素键 -> 新顶点索引；同时累加位置求平均
    std::unordered_map<uint64_t,uint32_t> voxel;
    std::vector<Vec3> sumPos;
    std::vector<int> cnt;
    std::vector<uint32_t> remap(src.pos.size());
    auto key=[&](int ix,int iy,int iz)->uint64_t {
        return ((uint64_t)(uint32_t)ix<<40) ^ ((uint64_t)(uint32_t)iy<<20) ^ (uint64_t)(uint32_t)iz;
    };
    for (size_t i=0;i<src.pos.size();++i) {
        const Vec3& p=src.pos[i];
        int ix=(int)std::floor((p.x-lo.x)*inv);
        int iy=(int)std::floor((p.y-lo.y)*inv);
        int iz=(int)std::floor((p.z-lo.z)*inv);
        // 最高位区分边界簇与普通簇：同一体素内也不互相合并。
        uint64_t k=key(ix,iy,iz) | (boundary[i] ? 0x8000000000000000ULL : 0ULL);
        auto it=voxel.find(k);
        uint32_t id;
        if (it==voxel.end()) {
            id=(uint32_t)sumPos.size();
            voxel[k]=id;
            sumPos.push_back(Vec3(0,0,0));
            cnt.push_back(0);
        } else id=it->second;
        remap[i]=id;
        sumPos[id]+=p;
        ++cnt[id];
    }
    // 先算聚类后的代表顶点
    std::vector<Vec3> cpos(sumPos.size());
    for (size_t i=0;i<sumPos.size();++i)
        cpos[i]=sumPos[i]*(1.0f/(float)std::max(1,cnt[i]));

    // 逐面法线：每个三角形用 3 个独立顶点，避免聚类后平滑法线
    // 与面朝向不一致造成暗斑（背面剔除只看绕序，但光照看法线）
    Mesh out;
    out.name=src.name+"(简化)";
    out.pos.reserve(src.idx.size());
    out.nor.reserve(src.idx.size());
    out.idx.reserve(src.idx.size());
    if (src.hasColors()) out.col.reserve(src.idx.size());
    out.textures=src.textures;   // 简化只改几何，贴图随网格保留
    bool useUV=src.hasUV();
    bool useTex=!src.texId.empty() && src.texId.size()==src.pos.size();
    if (useUV) out.uv.reserve(src.idx.size());
    if (useTex) out.texId.reserve(src.idx.size());
    for (size_t i=0;i<src.idx.size();i+=3) {
        uint32_t a=remap[src.idx[i]], b=remap[src.idx[i+1]], c=remap[src.idx[i+2]];
        if (a==b || b==c || a==c) continue;  // 退化面丢弃
        Vec3 pa=cpos[a], pb=cpos[b], pc=cpos[c];
        Vec3 n=normalize(cross(pb-pa,pc-pa));
        uint32_t base=(uint32_t)out.pos.size();
        out.pos.push_back(pa); out.pos.push_back(pb); out.pos.push_back(pc);
        out.nor.push_back(n);  out.nor.push_back(n);  out.nor.push_back(n);
        // 简化后仍保留颜色：必须取**原始三角形三个顶点**的颜色均值。
        // 旧实现误用体素簇 ID a/b/c 当顶点索引，颜色取错且可能越界。
        if (src.hasColors()) {
            Vec3 fc(0,0,0);
            for (int j=0;j<3;++j) fc+=src.col[src.idx[i+j]];
            fc=fc*(1.0f/3.0f);
            out.col.push_back(fc); out.col.push_back(fc); out.col.push_back(fc);
        }
        // UV / 贴图逐顶点保留原始索引对应的坐标。旧实现把三个顶点都写成首顶点 UV，
        // 简化后每个三角形会塌成一坨单色，贴图位置看起来完全错乱。
        if (useUV || useTex) {
            for (int j=0;j<3;++j) {
                uint32_t srcIdx=src.idx[i+j];
                if (useUV) out.uv.push_back(src.uv[srcIdx]);
                if (useTex) out.texId.push_back((srcIdx<(uint32_t)src.texId.size())?src.texId[srcIdx]:-1);
            }
        }
        out.idx.push_back(base); out.idx.push_back(base+1); out.idx.push_back(base+2);
    }
    return out;
}

// 角度加权重算法线：顶点处累加邻面法线 × 该顶点处的夹角。
// 面积加权对细长三角形会把法线拉向大面；角度加权更适合查看器的平滑着色。
void computeNormalsAngleWeighted(Mesh& m) {
    m.nor.assign(m.pos.size(),Vec3(0,0,0));
    for (size_t i=0;i+2<m.idx.size();i+=3) {
        const uint32_t vi[3]={m.idx[i],m.idx[i+1],m.idx[i+2]};
        const Vec3& a=m.pos[vi[0]]; const Vec3& b=m.pos[vi[1]]; const Vec3& c=m.pos[vi[2]];
        Vec3 fn=cross(b-a,c-a);
        float area=length(fn);
        if (area<1e-12f) continue;
        fn=fn*(1.0f/area);
        float ang[3];
        const Vec3* p[3]={&a,&b,&c};
        for (int k=0;k<3;++k) {
            Vec3 u=*p[(k+1)%3]-*p[k], v=*p[(k+2)%3]-*p[k];
            float d=dot(u,v)/(length(u)*length(v)+1e-20f);
            d=std::max(-1.0f,std::min(1.0f,d));
            ang[k]=std::acos(d);
        }
        for (int k=0;k<3;++k) m.nor[vi[k]]+=fn*ang[k];
    }
    for (size_t i=0;i<m.nor.size();++i) m.nor[i]=normalize(m.nor[i]);
}

// 显式补洞工具：默认不调用，避免把 case_builder 的安装孔等设计开孔填掉。
// 只处理边数 <= maxHoleEdges 的开放环；补面后重算法线。
bool fillMeshHoles(Mesh& m, size_t maxHoleEdges) {
    if (maxHoleEdges<3 || m.idx.size()<3) return false;
    float eps=weldEpsilon(m);
    std::vector<uint32_t> wid; size_t n=0;
    weldVertices(m,eps,wid,n);

    typedef std::pair<uint32_t,uint32_t> WPair;
    std::map<WPair,int> cnt;
    for (size_t i=0;i+2<m.idx.size();i+=3) {
        uint32_t v[3]={wid[m.idx[i]],wid[m.idx[i+1]],wid[m.idx[i+2]]};
        for (int k=0;k<3;++k) {
            uint32_t a=v[k], b=v[(k+1)%3];
            if (a==b) continue;
            if (a>b) std::swap(a,b);
            ++cnt[std::make_pair(a,b)];
        }
    }
    // 有向开放边：键是焊接后的顶点对，值是原始顶点索引。
    std::map<WPair,std::pair<uint32_t,uint32_t> > dirs;
    for (size_t i=0;i+2<m.idx.size();i+=3) {
        for (int k=0;k<3;++k) {
            uint32_t ia=m.idx[i+k], ib=m.idx[i+(k+1)%3];
            WPair e(wid[ia],wid[ib]);
            WPair can=e;
            if (can.first>can.second) std::swap(can.first,can.second);
            if (cnt[can]==1) dirs[e]=std::make_pair(ia,ib);
        }
    }
    if (dirs.empty()) return false;

    std::set<WPair> used;
    size_t filled=0;
    for (std::map<WPair,std::pair<uint32_t,uint32_t> >::const_iterator it=dirs.begin();
         it!=dirs.end();++it) {
        WPair start=it->first;
        if (used.count(start)) continue;
        std::vector<WPair> loop;
        WPair cur=start;
        bool closed=false;
        for (;;) {
            used.insert(cur);
            loop.push_back(cur);
            // 找以当前终点为起点的下一开放边
            std::map<WPair,std::pair<uint32_t,uint32_t> >::const_iterator nx=dirs.begin();
            for (;nx!=dirs.end();++nx)
                if (nx->first.first==cur.second && !used.count(nx->first)) break;
            if (nx==dirs.end()) break;
            // 闭合边也要计入环，否则四边形孔被当成三角形，只补出一个面。
            if (nx->first.second==start.first) {
                used.insert(nx->first); loop.push_back(nx->first); closed=true; break;
            }
            cur=nx->first;
        }
        if (!closed || loop.size()<3 || loop.size()>maxHoleEdges) continue;

        std::vector<Vec3> pts;
        for (size_t k=0;k<loop.size();++k)
            pts.push_back(m.pos[dirs[loop[k]].first]);
        std::vector<int> tri;
        ext::triangulatePolygon(pts,tri);
        if (tri.size()<3) continue;

        std::vector<std::array<uint32_t,3> > added;
        for (size_t k=0;k+2<tri.size();k+=3) {
            std::array<uint32_t,3> t;
            for (int j=0;j<3;++j) {
                size_t li=(size_t)tri[k+j];
                if (li>=loop.size()) { t={{0,0,0}}; break; }
                t[j]=dirs[loop[li]].first;
            }
            if (t[0]!=t[1] && t[1]!=t[2] && t[0]!=t[2]) added.push_back(t);
        }
        if (added.empty()) continue;
        // 让补面的边界方向与原有面相反，才能保持一致的法线绕序。
        int score=0;
        for (size_t k=0;k<added.size();++k) {
            const std::array<uint32_t,3>& t=added[k];
            for (int j=0;j<3;++j) {
                WPair e(wid[t[j]],wid[t[(j+1)%3]]);
                WPair rev(e.second,e.first);
                if (dirs.count(e)) ++score;
                if (dirs.count(rev)) --score;
            }
        }
        for (size_t k=0;k<added.size();++k) {
            std::array<uint32_t,3> t=added[k];
            if (score>0) std::swap(t[1],t[2]);
            m.idx.push_back(t[0]); m.idx.push_back(t[1]); m.idx.push_back(t[2]);
            ++filled;
        }
    }
    if (filled) m.computeNormals();
    return filled>0;
}

// ---------- STL ----------
// 通过文件大小判定二进制 STL: 84 + 50*N
static bool isBinarySTL(std::ifstream& f, size_t fileSize, uint32_t& triCount) {
    if (fileSize<84) return false;
    f.clear(); f.seekg(80, std::ios::beg);
    uint32_t n=0;
    f.read((char*)&n, 4);
    if (!f) return false;
    if (fileSize == 84u + (size_t)n*50u) { triCount=n; return true; }
    return false;
}

bool loadSTL(const std::string& path, Mesh& out, std::string* err) {
    out.clear();
    std::ifstream f = openMeshFile(path, std::ios::binary);
    if (!f) { if(err) *err="无法打开文件: "+path; return false; }
    f.seekg(0,std::ios::end); size_t sz=(size_t)f.tellg(); f.seekg(0,std::ios::beg);

    uint32_t n=0;
    if (isBinarySTL(f, sz, n)) {
        f.clear(); f.seekg(84,std::ios::beg);
        for (uint32_t t=0;t<n;++t) {
            float v[12];
            f.read((char*)v, 48);
            if (!f) { if(err) *err="STL 数据截断"; return false; }
            Vec3 nv(v[0],v[1],v[2]);
            uint32_t base=(uint32_t)out.pos.size();
            const float* p[3] = {v+3, v+6, v+9};
            for (int k=0;k<3;++k) { out.pos.push_back(Vec3(p[k][0],p[k][1],p[k][2])); out.nor.push_back(nv); }
            out.idx.push_back(base); out.idx.push_back(base+1); out.idx.push_back(base+2);
            char attr[2]; f.read(attr,2);
        }
        out.name="STL(binary)";
        return true;
    }

    // ASCII
    f.clear(); f.seekg(0,std::ios::beg);
    std::string line;
    std::vector<Vec3> verts;
    Vec3 curN(0,0,1);
    while (std::getline(f,line)) {
        std::istringstream is(line);
        std::string kw; is>>kw;
        if (kw=="facet") {
            std::string t; is>>t;
            if (t=="normal") { float x,y,z; is>>x>>y>>z; curN=Vec3(x,y,z); }
        } else if (kw=="vertex") {
            float x,y,z; if (is>>x>>y>>z) verts.push_back(Vec3(x,y,z));
        }
        if (verts.size()>=3) {
            uint32_t base=(uint32_t)out.pos.size();
            for (int k=0;k<3;++k) { out.pos.push_back(verts[k]); out.nor.push_back(curN); }
            out.idx.push_back(base); out.idx.push_back(base+1); out.idx.push_back(base+2);
            verts.clear();
        }
    }
    if (out.idx.empty()) { if(err) *err="未识别的 STL 格式"; return false; }
    out.name="STL(ascii)";
    return true;
}

bool saveSTL(const std::string& path, const Mesh& m, std::string* err) {
    std::ofstream f = saveMeshFile(path, std::ios::binary);
    if (!f) { if(err) *err="无法写入: "+path; return false; }
    char header[80]; std::memset(header,0,80);
    std::strcpy(header,"PCB Case Tool - generated");
    f.write(header,80);
    uint32_t n=(uint32_t)(m.idx.size()/3);
    f.write((char*)&n,4);
    for (size_t i=0;i<m.idx.size();i+=3) {
        Vec3 a=m.pos[m.idx[i]], b=m.pos[m.idx[i+1]], c=m.pos[m.idx[i+2]];
        Vec3 nv=normalize(cross(b-a,c-a));
        float v[12]={nv.x,nv.y,nv.z, a.x,a.y,a.z, b.x,b.y,b.z, c.x,c.y,c.z};
        f.write((char*)v,48);
        short attr=0; f.write((char*)&attr,2);
    }
    if (!f.good()) { if(err) *err="写入 STL 失败"; return false; }
    return true;
}

// ---------- OBJ ----------
// 只读 mtllib 中的 newmtl / Kd / map_Kd，不引入材质库依赖。
// 路径相对 OBJ 所在目录，并走宽字符通道以支持中文目录。
struct MtlEntry {
    Vec3 col;
    int tex=-1;              // out.textures 下标，-1 无贴图
    MtlEntry() : col(1,1,1) {}
};
static void loadMTLFile(const std::string& path, const std::string& objDir,
                        std::unordered_map<std::string,MtlEntry>& mats, Mesh& out) {
    std::ifstream f=openMeshFile(path,std::ios::in);
    if (!f) return;
    std::string cur, line;
    while (std::getline(f,line)) {
        std::istringstream is(line);
        std::string kw; is>>kw;
        if (kw=="newmtl") { is>>cur; mats[cur]=MtlEntry(); }
        else if (kw=="Kd" && !cur.empty()) {
            float r,g,b;
            if (is>>r>>g>>b) mats[cur].col=normColor(r,g,b);
        }
        else if (kw=="map_Kd" && !cur.empty()) {
            std::string rest; std::getline(is,rest);
            size_t p=rest.find_first_not_of(" \t\r\n");
            if (p==std::string::npos || rest[p]=='-') continue;   // 忽略 -s/-o 等选项
            std::string texPath=rest.substr(p);
            while (!texPath.empty() && (texPath.back()=='\r' || texPath.back()==' ')) texPath.pop_back();
            bool absolute=!texPath.empty() && (texPath[0]=='/' || texPath[0]=='\\'
                           || (texPath.size()>1 && texPath[1]==':'));
            MeshTexture tex;
            // OBJ/Blender 的 UV 原点在左下（v=0 是图片底行，stb 首行是顶行），需翻转 V；
            // glTF 规范 UV 原点在左上，不翻转。两者不可统一。
            if (loadTextureFile(absolute?texPath:(objDir+texPath),true,tex,nullptr)) {
                out.textures.push_back(tex);
                mats[cur].tex=(int)out.textures.size()-1;
            }
        }
    }
}

bool loadOBJ(const std::string& path, Mesh& out, std::string* err) {
    out.clear();
    std::ifstream f = openMeshFile(path, std::ios::in);
    if (!f) { if(err) *err="无法打开文件: "+path; return false; }
    std::vector<Vec3> vp, vn, vc;
    std::vector<Vec2> vt;
    std::vector<char> hasVC;
    std::unordered_map<std::string,MtlEntry> mats;
    Vec3 faceCol(1,1,1);
    int faceTex=-1;
    bool anyCol=false, anyTex=false;
    int faceLines = 0;
    std::string line;
    while (std::getline(f,line)) {
        if (line.empty()||line[0]=='#') continue;
        std::istringstream is(line);
        std::string kw; is>>kw;
        if (kw=="v") {
            float x,y,z;
            if (is>>x>>y>>z) {
                vp.push_back(Vec3(x,y,z));
                // OBJ 扩展写法 "v x y z r g b"；缺颜色时填白
                float r,g,b;
                if (is>>r>>g>>b) { vc.push_back(normColor(r,g,b)); hasVC.push_back(1); anyCol=true; }
                else             { vc.push_back(Vec3(1,1,1));      hasVC.push_back(0); }
            }
        }
        else if (kw=="vn") { float x,y,z; if(is>>x>>y>>z) vn.push_back(Vec3(x,y,z)); }
        else if (kw=="vt") { float u,v; if(is>>u>>v) vt.push_back(Vec2(u,v)); }
        else if (kw=="mtllib") {
            std::string lib;
            size_t slash=path.find_last_of("\\/");
            std::string dir=(slash==std::string::npos)?"":path.substr(0,slash+1);
            while (is>>lib) loadMTLFile(dir+lib,dir,mats,out);
        }
        else if (kw=="usemtl") {
            std::string name; is>>name;
            std::unordered_map<std::string,MtlEntry>::iterator it=mats.find(name);
            faceCol=(it==mats.end())?Vec3(1,1,1):it->second.col;
            faceTex=(it==mats.end())?-1:it->second.tex;
            if (it!=mats.end()) anyCol=true;
            if (faceTex>=0) anyTex=true;
        }
        else if (kw=="f") {
            ++faceLines;
            bool hasVT = !vt.empty();   // OBJ 自带 vt 就保留，不依赖 MTL 是否提供贴图
            std::vector<int> vi, ni, ti;
            std::string tok;
            while (is>>tok) {
                // 支持 v / v/vt / v//vn / v/vt/vn
                size_t s1=tok.find('/');
                std::string sv = s1==std::string::npos?tok:tok.substr(0,s1);
                int v=std::atoi(sv.c_str()), t=-1, nnx=0;   // t=-1 表示该顶点没有 vt 索引
                if (s1!=std::string::npos) {
                    size_t s2=tok.find('/',s1+1);
                    std::string st=(s2==std::string::npos)?tok.substr(s1+1):tok.substr(s1+1,s2-s1-1);
                    if (!st.empty()) t=std::atoi(st.c_str());
                    if (s2!=std::string::npos && s2+1<tok.size())
                        nnx=std::atoi(tok.substr(s2+1).c_str());
                }
                auto fix=[](int i,size_t n)->int{ return i>0?i-1:(i<0?(int)n+i:i); };
                vi.push_back(fix(v,vp.size())); ni.push_back(fix(nnx,vn.size()));
                ti.push_back(t>=0?fix(t,vt.size()):-1);
            }
            // 三角化（fan）
            for (size_t k=1;k+1<vi.size();++k) {
                int tri[3]={vi[0],vi[k],vi[k+1]};
                int ntr[3]={ni[0],ni[k],ni[k+1]};
                int ttr[3]={ti[0],ti[k],ti[k+1]};
                // 先校验索引合法性，避免部分写入导致越界
                bool valid=true;
                for (int j=0;j<3;++j)
                    if (tri[j]<0 || tri[j]>=(int)vp.size()) { valid=false; break; }
                if (!valid) continue;
                bool hasN = (ntr[0]>=0 && ntr[1]>=0 && ntr[2]>=0
                          && ntr[0]<(int)vn.size() && ntr[1]<(int)vn.size() && ntr[2]<(int)vn.size());
                uint32_t base=(uint32_t)out.pos.size();
                for (int j=0;j<3;++j) {
                    out.pos.push_back(vp[tri[j]]);
                    // 顶点色优先，否则用当前 usemtl 的 Kd（贴图时作为调制色）
                    Vec3 c=faceCol;
                    if (tri[j]>=0 && tri[j]<(int)hasVC.size() && hasVC[tri[j]]) c=vc[tri[j]];
                    out.col.push_back(c);
                    // OBJ 自带 vt 时必须保留 UV，即使 MTL 里没有贴图：
                    // 之后单独拖入贴图会走 applyTextureToMesh，那里仅在 hasUV() 为真时
                    // 采用模型原始 UV，否则退化成 XZ 平面投影，导致贴图位置完全错乱。
                    if (hasVT || anyTex) {
                        Vec2 uv(0,0);
                        if (ttr[j]>=0 && ttr[j]<(int)vt.size()) uv=vt[ttr[j]];
                        out.uv.push_back(uv);
                    }
                    if (anyTex) out.texId.push_back(faceTex);
                }
                if (hasN) {
                    for (int j=0;j<3;++j) out.nor.push_back(vn[ntr[j]]);
                } else {
                    Vec3 a=out.pos[base],b=out.pos[base+1],c=out.pos[base+2];
                    Vec3 nn=normalize(cross(b-a,c-a));
                    for (int j=0;j<3;++j) out.nor.push_back(nn);
                }
                out.idx.push_back(base); out.idx.push_back(base+1); out.idx.push_back(base+2);
            }
        }
    }
    if (out.idx.empty()) {
        if (err) {
            if (faceLines==0)
                *err="文件里没有面(f)定义，不是文本 OBJ 模型（编译生成的 .obj 目标文件属正常）";
            else
                *err="OBJ 面索引无效或越界，请检查 f 行顶点编号（应从 1 开始）";
        }
        return false;
    }
    // 没有颜色信息时清空，让查看器回退到配置里的统一颜色
    if (!anyCol) out.col.clear();
    out.name="OBJ";
    return true;
}

// ---------- OBJ 导出 ----------
bool saveOBJ(const std::string& path, const Mesh& m, std::string* err) {
    if (m.idx.size()%3 != 0) { if(err) *err="网格索引不是 3 的倍数"; return false; }
    if (m.nor.size() != m.pos.size()) { if(err) *err="法线数量与顶点数量不一致"; return false; }
    std::ofstream f = saveMeshFile(path, std::ios::out);
    if (!f) { if(err) *err="无法写入: "+path; return false; }
    f << std::setprecision(9);
    bool withColor=m.hasColors();
    f << "# PCB Case Tool - generated\n";
    if (withColor) f << "# vertex colors: v x y z r g b (0..1)\n";
    f << "o " << (m.name.empty()?std::string("mesh"):m.name) << "\n";
    for (size_t i=0;i<m.pos.size();++i) {
        f << "v " << m.pos[i].x << " " << m.pos[i].y << " " << m.pos[i].z;
        if (withColor)
            f << " " << m.col[i].x << " " << m.col[i].y << " " << m.col[i].z;
        f << "\n";
    }
    for (size_t i=0;i<m.nor.size();++i)
        f << "vn " << m.nor[i].x << " " << m.nor[i].y << " " << m.nor[i].z << "\n";
    // 用 v//vn 写法：索引从 1 开始，法线与顶点一一对应，本项目的 loadOBJ 可直接回读
    for (size_t i=0;i<m.idx.size();i+=3) {
        uint32_t a=m.idx[i]+1, b=m.idx[i+1]+1, c=m.idx[i+2]+1;
        f << "f " << a << "//" << a << " " << b << "//" << b << " " << c << "//" << c << "\n";
    }
    if (!f.good()) { if(err) *err="写入 OBJ 失败"; return false; }
    return true;
}

