#include "mesh.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <limits>
#include <cmath>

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
    dst.pos.insert(dst.pos.end(), src.pos.begin(), src.pos.end());
    dst.nor.insert(dst.nor.end(), src.nor.begin(), src.nor.end());
    for (size_t i=0;i<src.idx.size();++i) dst.idx.push_back(base+src.idx[i]);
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
    std::ifstream f(path, std::ios::binary);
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
    std::ofstream f(path, std::ios::binary);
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
bool loadOBJ(const std::string& path, Mesh& out, std::string* err) {
    out.clear();
    std::ifstream f(path);
    if (!f) { if(err) *err="无法打开文件: "+path; return false; }
    std::vector<Vec3> vp, vn;
    int faceLines = 0;
    std::string line;
    while (std::getline(f,line)) {
        if (line.empty()||line[0]=='#') continue;
        std::istringstream is(line);
        std::string kw; is>>kw;
        if (kw=="v") { float x,y,z; if(is>>x>>y>>z) vp.push_back(Vec3(x,y,z)); }
        else if (kw=="vn") { float x,y,z; if(is>>x>>y>>z) vn.push_back(Vec3(x,y,z)); }
        else if (kw=="f") {
            ++faceLines;
            std::vector<int> vi, ni;
            std::string tok;
            while (is>>tok) {
                int v=0,nnx=0;
                // 支持 v / v/vt / v//vn / v/vt/vn
                size_t s1=tok.find('/');
                std::string sv = s1==std::string::npos?tok:tok.substr(0,s1);
                v=std::atoi(sv.c_str());
                if (s1!=std::string::npos) {
                    size_t s2=tok.find('/',s1+1);
                    if (s2!=std::string::npos && s2+1<tok.size())
                        nnx=std::atoi(tok.substr(s2+1).c_str());
                }
                auto fix=[](int i,size_t n)->int{ return i>0?i-1:(i<0?(int)n+i:i); };
                vi.push_back(fix(v,vp.size())); ni.push_back(fix(nnx,vn.size()));
            }
            // 三角化（fan）
            for (size_t k=1;k+1<vi.size();++k) {
                int tri[3]={vi[0],vi[k],vi[k+1]};
                int ntr[3]={ni[0],ni[k],ni[k+1]};
                // 先校验索引合法性，避免部分写入导致越界
                bool valid=true;
                for (int j=0;j<3;++j)
                    if (tri[j]<0 || tri[j]>=(int)vp.size()) { valid=false; break; }
                if (!valid) continue;
                bool hasN = (ntr[0]>=0 && ntr[1]>=0 && ntr[2]>=0
                          && ntr[0]<(int)vn.size() && ntr[1]<(int)vn.size() && ntr[2]<(int)vn.size());
                uint32_t base=(uint32_t)out.pos.size();
                for (int j=0;j<3;++j) out.pos.push_back(vp[tri[j]]);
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
    out.name="OBJ";
    return true;
}
