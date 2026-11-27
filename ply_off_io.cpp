// PLY / OFF 读写：无第三方几何库，顶点按面展开（与 OBJ 载入风格一致）。
#include "mesh_formats.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

static std::string trimCR(const std::string& s) {
    return (!s.empty() && s[s.size()-1]=='\r') ? s.substr(0,s.size()-1) : s;
}

// ---------------- PLY ----------------
enum PType { PT_CHAR, PT_UCHAR, PT_SHORT, PT_USHORT, PT_INT, PT_UINT, PT_FLOAT, PT_DOUBLE };
struct PProp { std::string name; PType type; };

static bool ptypeOf(const std::string& s, PType& t) {
    if (s=="char"||s=="int8")        { t=PT_CHAR;   return true; }
    if (s=="uchar"||s=="uint8")      { t=PT_UCHAR;  return true; }
    if (s=="short"||s=="int16")      { t=PT_SHORT;  return true; }
    if (s=="ushort"||s=="uint16")    { t=PT_USHORT; return true; }
    if (s=="int"||s=="int32")        { t=PT_INT;    return true; }
    if (s=="uint"||s=="uint32")      { t=PT_UINT;   return true; }
    if (s=="float"||s=="float32")    { t=PT_FLOAT;  return true; }
    if (s=="double"||s=="float64")   { t=PT_DOUBLE; return true; }
    return false;
}
static size_t ptypeSize(PType t) {
    switch (t) {
        case PT_CHAR: case PT_UCHAR: return 1;
        case PT_SHORT: case PT_USHORT: return 2;
        case PT_INT: case PT_UINT: case PT_FLOAT: return 4;
        default: return 8;
    }
}
static double propValue(const char* p, PType t) {
    switch (t) {
        case PT_CHAR:   return *(const signed char*)p;
        case PT_UCHAR:  return *(const unsigned char*)p;
        case PT_SHORT:  return *(const short*)p;
        case PT_USHORT: return *(const unsigned short*)p;
        case PT_INT:    return *(const int*)p;
        case PT_UINT:   return *(const unsigned int*)p;
        case PT_FLOAT:  return *(const float*)p;
        default:        return *(const double*)p;
    }
}

bool loadPLY(const std::string& path, Mesh& out, std::string* err) {
    out.clear();
    std::ifstream f=openMeshFile(path,std::ios::binary);
    if (!f) { if(err) *err="无法打开文件: "+path; return false; }
    std::string line;
    if (!std::getline(f,line) || trimCR(line)!="ply") {
        if(err) *err="不是 PLY 文件（首行应为 ply）";
        return false;
    }
    bool binary=false;
    size_t nVert=0, nFace=0;
    std::vector<PProp> vprops;
    PType countType=PT_UCHAR, indexType=PT_INT;
    bool gotHeader=false;
    while (std::getline(f,line)) {
        line=trimCR(line);
        std::istringstream is(line);
        std::string kw; is>>kw;
        if (kw=="format") {
            std::string fmt, ver; is>>fmt>>ver;
            if (fmt=="binary_little_endian") binary=true;
            else if (fmt=="ascii") binary=false;
            else { if(err) *err="不支持的 PLY 格式: "+fmt; return false; }
        } else if (kw=="element") {
            std::string name; size_t n; is>>name>>n;
            if (name=="vertex") nVert=n;
            else if (name=="face") nFace=n;
        } else if (kw=="property") {
            std::string t, a; is>>t>>a;
            PType pt;
            if (t=="list") {
                std::string it; is>>it;   // a=计数类型，it=索引类型
                if (!ptypeOf(a,countType) || !ptypeOf(it,indexType)) {
                    if(err) *err="PLY 面索引类型无法识别";
                    return false;
                }
            } else if (ptypeOf(t,pt)) {
                vprops.push_back({a,pt});
            }
        } else if (kw=="end_header") { gotHeader=true; break; }
    }
    if (!gotHeader || nVert==0 || nFace==0 || vprops.empty()) {
        if(err) *err="PLY 头不完整或没有顶点/面定义";
        return false;
    }

    std::vector<Vec3> verts(nVert), nors(nVert,Vec3(0,0,1));
    std::vector<Vec3> cols(nVert,Vec3(1,1,1));
    std::vector<char> hasNor(nVert,0), hasCol(nVert,0);
    int idxX=-1,idxY=-1,idxZ=-1,idxNX=-1,idxNY=-1,idxNZ=-1;
    int idxR=-1,idxG=-1,idxB=-1;
    for (size_t i=0;i<vprops.size();++i) {
        const std::string& n=vprops[i].name;
        if (n=="x") idxX=(int)i; else if (n=="y") idxY=(int)i; else if (n=="z") idxZ=(int)i;
        else if (n=="nx") idxNX=(int)i; else if (n=="ny") idxNY=(int)i; else if (n=="nz") idxNZ=(int)i;
        else if (n=="red"||n=="r"||n=="diffuse_red") idxR=(int)i;
        else if (n=="green"||n=="g"||n=="diffuse_green") idxG=(int)i;
        else if (n=="blue"||n=="b"||n=="diffuse_blue") idxB=(int)i;
    }
    if (idxX<0||idxY<0||idxZ<0) { if(err) *err="PLY 缺少 x/y/z 顶点属性"; return false; }

    if (binary) {
        size_t stride=0;
        for (size_t i=0;i<vprops.size();++i) stride+=ptypeSize(vprops[i].type);
        std::vector<char> rec(stride);
        for (size_t v=0;v<nVert;++v) {
            f.read(rec.data(),(std::streamsize)stride);
            if (!f) { if(err) *err="PLY 顶点数据截断"; return false; }
            size_t off=0; double val[8]={0,0,0,0,0,0,0,0};
            for (size_t p=0;p<vprops.size();++p) {
                val[p]=propValue(rec.data()+off,vprops[p].type);
                off+=ptypeSize(vprops[p].type);
            }
            verts[v]=Vec3((float)val[idxX],(float)val[idxY],(float)val[idxZ]);
            if (idxNX>=0&&idxNY>=0&&idxNZ>=0) {
                nors[v]=Vec3((float)val[idxNX],(float)val[idxNY],(float)val[idxNZ]);
                hasNor[v]=1;
            }
            if (idxR>=0&&idxG>=0&&idxB>=0) {
                auto normColor=[&](double c)->float {
                    if (c<0) c=0;
                    if (c>1) c/=255.0;
                    return (float)std::max(0.0,std::min(1.0,c));
                };
                cols[v]=Vec3(normColor(val[idxR]),normColor(val[idxG]),normColor(val[idxB]));
                hasCol[v]=1;
            }
        }
    } else {
        for (size_t v=0;v<nVert;++v) {
            if (!std::getline(f,line)) { if(err) *err="PLY 顶点数据截断"; return false; }
            std::istringstream is(trimCR(line));
            std::vector<double> val(vprops.size(),0.0);
            for (size_t p=0;p<vprops.size();++p) {
                std::string tok;
                if (!(is>>tok)) { if(err) *err="PLY 顶点属性不足"; return false; }
                val[p]=std::strtod(tok.c_str(),nullptr);
            }
            verts[v]=Vec3((float)val[idxX],(float)val[idxY],(float)val[idxZ]);
            if (idxNX>=0&&idxNY>=0&&idxNZ>=0) {
                nors[v]=Vec3((float)val[idxNX],(float)val[idxNY],(float)val[idxNZ]); hasNor[v]=1;
            }
            if (idxR>=0&&idxG>=0&&idxB>=0) {
                auto normColor=[&](double c)->float {
                    if (c<0) c=0;
                    if (c>1) c/=255.0;
                    return (float)std::max(0.0,std::min(1.0,c));
                };
                cols[v]=Vec3(normColor(val[idxR]),normColor(val[idxG]),normColor(val[idxB])); hasCol[v]=1;
            }
        }
    }

    auto emitTri=[&](uint32_t a,uint32_t b,uint32_t c) {
        if (a>=nVert||b>=nVert||c>=nVert) return;
        uint32_t base=(uint32_t)out.pos.size();
        const uint32_t ids[3]={a,b,c};
        for (int k=0;k<3;++k) {
            out.pos.push_back(verts[ids[k]]);
            out.nor.push_back(hasNor[ids[k]]?nors[ids[k]]:Vec3(0,0,1));
            if (hasCol[ids[k]]) out.col.push_back(cols[ids[k]]);
        }
        if (!(hasNor[a]&&hasNor[b]&&hasNor[c])) {
            Vec3 n=normalize(cross(verts[b]-verts[a],verts[c]-verts[a]));
            out.nor[base]=out.nor[base+1]=out.nor[base+2]=n;
        }
        out.idx.push_back(base); out.idx.push_back(base+1); out.idx.push_back(base+2);
    };

    if (binary) {
        for (size_t fc=0;fc<nFace;++fc) {
            std::vector<char> cb(ptypeSize(countType));
            f.read(cb.data(),(std::streamsize)cb.size());
            if (!f) { if(err) *err="PLY 面数据截断"; return false; }
            uint32_t n=(uint32_t)propValue(cb.data(),countType);
            if (n<3||n>64) { if(err) *err="PLY 面顶点数异常"; return false; }
            std::vector<uint32_t> ids(n);
            std::vector<char> ib(ptypeSize(indexType));
            for (uint32_t k=0;k<n;++k) {
                f.read(ib.data(),(std::streamsize)ib.size());
                if (!f) { if(err) *err="PLY 面索引截断"; return false; }
                ids[k]=(uint32_t)propValue(ib.data(),indexType);
            }
            for (uint32_t k=1;k+1<n;++k) emitTri(ids[0],ids[k],ids[k+1]);
        }
    } else {
        for (size_t fc=0;fc<nFace;++fc) {
            if (!std::getline(f,line)) { if(err) *err="PLY 面数据截断"; return false; }
            std::istringstream is(trimCR(line));
            int n=0; is>>n;
            if (n<3||n>64) { if(err) *err="PLY 面顶点数异常"; return false; }
            std::vector<uint32_t> ids(n);
            for (int k=0;k<n;++k) { int v=-1; is>>v; ids[k]=(uint32_t)std::max(0,v); }
            for (int k=1;k+1<n;++k) emitTri(ids[0],ids[k],ids[k+1]);
        }
    }
    if (out.idx.empty()) { if(err) *err="PLY 没有有效三角形"; return false; }
    if (!hasCol[0]) {
        bool any=false;
        for (size_t i=0;i<hasCol.size();++i) if (hasCol[i]) { any=true; break; }
        if (!any) out.col.clear();
    }
    out.name="PLY";
    return true;
}

bool savePLY(const std::string& path, const Mesh& m, std::string* err) {
    if (m.pos.empty() || m.idx.size()%3!=0) { if(err) *err="网格没有可导出的三角形"; return false; }
    std::ofstream f=saveMeshFile(path,std::ios::out|std::ios::binary);
    if (!f) { if(err) *err="无法写入: "+path; return false; }
    bool withColor=m.hasColors();
    f << "ply\nformat ascii 1.0\ncomment PCB Case Tool - generated\n"
      << "element vertex " << m.pos.size() << "\n"
      << "property float x\nproperty float y\nproperty float z\n"
      << "property float nx\nproperty float ny\nproperty float nz\n";
    if (withColor)
        f << "property uchar red\nproperty uchar green\nproperty uchar blue\n";
    f << "element face " << m.idx.size()/3 << "\n"
      << "property list uchar int vertex_indices\nend_header\n";
    f << std::setprecision(9);
    for (size_t i=0;i<m.pos.size();++i) {
        f << m.pos[i].x << ' ' << m.pos[i].y << ' ' << m.pos[i].z << ' '
          << m.nor[i].x << ' ' << m.nor[i].y << ' ' << m.nor[i].z;
        if (withColor) {
            auto byte=[](float c)->int {
                return (int)std::max(0.0,std::min(255.0,std::floor(c*255.0+0.5)));
            };
            f << ' ' << byte(m.col[i].x) << ' ' << byte(m.col[i].y) << ' ' << byte(m.col[i].z);
        }
        f << '\n';
    }
    for (size_t i=0;i<m.idx.size();i+=3)
        f << "3 " << m.idx[i] << ' ' << m.idx[i+1] << ' ' << m.idx[i+2] << '\n';
    if (!f.good()) { if(err) *err="写入 PLY 失败"; return false; }
    return true;
}

// ---------------- OFF ----------------
bool loadOFF(const std::string& path, Mesh& out, std::string* err) {
    out.clear();
    std::ifstream f=openMeshFile(path,std::ios::in);
    if (!f) { if(err) *err="无法打开文件: "+path; return false; }
    std::string line;
    if (!std::getline(f,line)) { if(err) *err="OFF 文件为空"; return false; }
    line=trimCR(line);
    bool hasColor=false, hasNormal=false;
    std::istringstream hs(line);
    std::string magic; hs>>magic;
    if (magic=="OFF"||magic=="NOFF"||magic=="COFF") {
        hasColor=(magic=="COFF"); hasNormal=(magic=="NOFF");
    } else if (magic.size()>=3 && magic.substr(magic.size()-3)=="OFF") {
        hasColor=(magic.find('C')!=std::string::npos);
        hasNormal=(magic.find('N')!=std::string::npos);
    } else { if(err) *err="不是 OFF 文件（首行应为 OFF/COFF/NOFF）"; return false; }
    size_t nv=0,nf=0;
    if (!(hs>>nv>>nf)) {
        do { if (!std::getline(f,line)) break; line=trimCR(line); }
        while (line.empty() || line[0]=='#');
        std::istringstream cs(line); cs>>nv>>nf;
    }
    if (nv==0||nf==0) { if(err) *err="OFF 顶点或面数为 0"; return false; }
    std::vector<Vec3> verts(nv),nors(nv,Vec3(0,0,1)),cols(nv,Vec3(1,1,1));
    std::vector<char> hasNor(nv,0);
    for (size_t i=0;i<nv;++i) {
        do { if (!std::getline(f,line)) { if(err) *err="OFF 顶点数据截断"; return false; }
             line=trimCR(line); }
        while (line.empty()||line[0]=='#');
        std::istringstream is(line);
        double x=0,y=0,z=0; is>>x>>y>>z;
        verts[i]=Vec3((float)x,(float)y,(float)z);
        if (hasColor) {
            double r=1,g=1,b=1; is>>r>>g>>b;
            auto nc=[](double c)->float {
                if (c<0) c=0;
                    if (c>1) c/=255.0;
                return (float)std::max(0.0,std::min(1.0,c));
            };
            cols[i]=Vec3(nc(r),nc(g),nc(b));
        }
        if (hasNormal) {
            double a=0,b=0,c=1; is>>a>>b>>c;
            nors[i]=Vec3((float)a,(float)b,(float)c); hasNor[i]=1;
        }
    }
    auto emitTri=[&](uint32_t a,uint32_t b,uint32_t c) {
        if (a>=nv||b>=nv||c>=nv) return;
        uint32_t base=(uint32_t)out.pos.size();
        const uint32_t ids[3]={a,b,c};
        Vec3 n=normalize(cross(verts[b]-verts[a],verts[c]-verts[a]));
        for (int k=0;k<3;++k) {
            out.pos.push_back(verts[ids[k]]);
            out.nor.push_back(hasNor[ids[k]]?nors[ids[k]]:n);
            if (hasColor) out.col.push_back(cols[ids[k]]);
        }
        out.idx.push_back(base); out.idx.push_back(base+1); out.idx.push_back(base+2);
    };
    for (size_t fi=0;fi<nf;++fi) {
        do { if (!std::getline(f,line)) { if(err) *err="OFF 面数据截断"; return false; }
             line=trimCR(line); }
        while (line.empty()||line[0]=='#');
        std::istringstream is(line);
        int n=0; is>>n;
        if (n<3||n>64) { if(err) *err="OFF 面顶点数异常"; return false; }
        std::vector<uint32_t> ids(n);
        for (int k=0;k<n;++k) { int v=-1; is>>v; ids[k]=(uint32_t)std::max(0,v); }
        for (int k=1;k+1<n;++k) emitTri(ids[0],ids[k],ids[k+1]);
    }
    if (out.idx.empty()) { if(err) *err="OFF 没有有效三角形"; return false; }
    if (!hasColor) out.col.clear();
    out.name="OFF";
    return true;
}

bool saveOFF(const std::string& path, const Mesh& m, std::string* err) {
    if (m.pos.empty() || m.idx.size()%3!=0) { if(err) *err="网格没有可导出的三角形"; return false; }
    std::ofstream f=saveMeshFile(path,std::ios::out);
    if (!f) { if(err) *err="无法写入: "+path; return false; }
    bool withColor=m.hasColors();
    f << (withColor?"COFF\n":"OFF\n") << m.pos.size() << ' ' << m.idx.size()/3 << " 0\n";
    f << std::setprecision(9);
    for (size_t i=0;i<m.pos.size();++i) {
        f << m.pos[i].x << ' ' << m.pos[i].y << ' ' << m.pos[i].z;
        if (withColor)
            f << ' ' << m.col[i].x << ' ' << m.col[i].y << ' ' << m.col[i].z;
        f << '\n';
    }
    for (size_t i=0;i<m.idx.size();i+=3)
        f << "3 " << m.idx[i] << ' ' << m.idx[i+1] << ' ' << m.idx[i+2] << '\n';
    if (!f.good()) { if(err) *err="写入 OFF 失败"; return false; }
    return true;
}
