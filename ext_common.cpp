#include "ext_common.h"
#include <zlib.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>

namespace ext {

std::string trim(const std::string& s) {
    size_t a=0, b=s.size();
    while (a<b && std::isspace((unsigned char)s[a])) ++a;
    while (b>a && std::isspace((unsigned char)s[b-1])) --b;
    return s.substr(a,b-a);
}
std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> r; size_t p=0;
    while (p<=s.size()) {
        size_t q=s.find(sep,p);
        if (q==std::string::npos) { r.push_back(s.substr(p)); break; }
        r.push_back(s.substr(p,q-p)); p=q+1;
    }
    return r;
}
std::string lower(std::string s) {
    for (size_t i=0;i<s.size();++i) s[i]=(char)std::tolower((unsigned char)s[i]);
    return s;
}

bool inflateData(const unsigned char* src, size_t n, std::vector<unsigned char>& out,
                 bool raw, std::string* err) {
    if (!src || n==0) { if (err) *err="空压缩数据"; return false; }
    z_stream zs; std::memset(&zs,0,sizeof(zs));
    if (inflateInit2(&zs, raw ? -15 : 15) != Z_OK) {
        if (err) *err="zlib 初始化失败";
        return false;
    }
    zs.next_in = const_cast<Bytef*>(src);
    zs.avail_in = (uInt)n;
    out.clear();
    unsigned char buf[32768];
    int ret;
    do {
        zs.next_out=buf; zs.avail_out=sizeof(buf);
        ret=inflate(&zs, Z_NO_FLUSH);
        if (ret!=Z_OK && ret!=Z_STREAM_END) break;
        out.insert(out.end(), buf, buf+sizeof(buf)-zs.avail_out);
        if (raw && zs.avail_in==0 && ret==Z_OK) break; // ZIP deflate 无 trailer
    } while (ret==Z_OK);
    inflateEnd(&zs);
    if (ret!=Z_STREAM_END && !(raw && zs.avail_in==0)) {
        if (err) *err="zlib 解压失败";
        return false;
    }
    return true;
}

static std::string decodeEntities(const std::string& s) {
    std::string r;
    for (size_t i=0;i<s.size();++i) {
        if (s[i]!='&') { r.push_back(s[i]); continue; }
        size_t q=s.find(';',i);
        if (q==std::string::npos || q-i>16) { r.push_back('&'); continue; }
        std::string e=s.substr(i+1,q-i-1);
        if (e=="amp") r.push_back('&');
        else if (e=="lt") r.push_back('<');
        else if (e=="gt") r.push_back('>');
        else if (e=="quot") r.push_back('"');
        else if (e=="apos") r.push_back('\'');
        else if (!e.empty() && e[0]=='#') {
            int base=(e.size()>1 && (e[1]=='x'||e[1]=='X'))?16:10;
            const char* num=e.c_str()+(base==16?2:1);
            long cp=strtol(num,0,base);
            if (cp>0 && cp<128) r.push_back((char)cp);
            else if (cp>=0x80 && cp<=0x7ff) {
                r.push_back((char)(0xc0|(cp>>6)));
                r.push_back((char)(0x80|(cp&0x3f)));
            } else if (cp>0x7ff && cp<=0xffff) {
                r.push_back((char)(0xe0|(cp>>12)));
                r.push_back((char)(0x80|((cp>>6)&0x3f)));
                r.push_back((char)(0x80|(cp&0x3f)));
            }
        } else { r.push_back('&'); r.append(e); r.push_back(';'); }
        i=q;
    }
    return r;
}

bool parseXML(const std::string& s, XmlNode& root, std::string* err) {
    root = XmlNode();
    std::vector<XmlNode*> stack; stack.push_back(&root);
    size_t i=0;
    while (i<s.size()) {
        if (s[i]!='<') {
            size_t q=s.find('<',i);
            if (q==std::string::npos) q=s.size();
            stack.back()->text += decodeEntities(s.substr(i,q-i));
            i=q; continue;
        }
        if (s.compare(i,4,"<!--")==0) {
            size_t q=s.find("-->",i+4);
            if (q==std::string::npos) { if(err)*err="XML 注释未闭合"; return false; }
            i=q+3; continue;
        }
        if (s.compare(i,9,"<![CDATA[")==0) {
            size_t q=s.find("]]>",i+9);
            if (q==std::string::npos) { if(err)*err="CDATA 未闭合"; return false; }
            stack.back()->text += s.substr(i+9,q-i-9); i=q+3; continue;
        }
        if (s.compare(i,2,"<?")==0) {
            size_t q=s.find("?>",i+2);
            if (q==std::string::npos) { if(err)*err="XML 声明未闭合"; return false; }
            i=q+2; continue;
        }
        if (s.compare(i,2,"<!")==0) {
            size_t q=s.find('>',i+2);
            if (q==std::string::npos) { if(err)*err="XML DOCTYPE 未闭合"; return false; }
            i=q+1; continue;
        }
        if (s.compare(i,2,"</")==0) {
            size_t q=s.find('>',i+2);
            if (q==std::string::npos) { if(err)*err="XML 结束标签未闭合"; return false; }
            std::string nm=trim(s.substr(i+2,q-i-2));
            if (stack.size()<=1 || stack.back()->name!=nm) {
                if (err) *err="XML 标签不匹配: "+nm;
                return false;
            }
            stack.pop_back(); i=q+1; continue;
        }
        // 开始标签
        size_t q=i+1;
        while (q<s.size() && !std::isspace((unsigned char)s[q]) && s[q]!='>' && s[q]!='/') ++q;
        if (q>=s.size()) { if(err)*err="XML 标签截断"; return false; }
        XmlNode node; node.name=s.substr(i+1,q-i-1);
        bool selfClose=false;
        while (q<s.size()) {
            while (q<s.size() && std::isspace((unsigned char)s[q])) ++q;
            if (q>=s.size()) break;
            if (s[q]=='>') { ++q; break; }
            if (s[q]=='/') {
                selfClose=true;
                size_t gt=s.find('>',q);
                if (gt==std::string::npos) { if(err)*err="XML 自闭合标签未闭合"; return false; }
                q=gt+1; break;
            }
            size_t a=q;
            while (q<s.size() && s[q]!='=' && !std::isspace((unsigned char)s[q])) ++q;
            std::string key=s.substr(a,q-a);
            while (q<s.size() && std::isspace((unsigned char)s[q])) ++q;
            if (q>=s.size() || s[q]!='=') { if(err)*err="XML 属性缺 '='"; return false; }
            ++q;
            while (q<s.size() && std::isspace((unsigned char)s[q])) ++q;
            if (q>=s.size() || (s[q]!='"' && s[q]!='\'')) { if(err)*err="XML 属性值未加引号"; return false; }
            char quote=s[q++]; size_t b=q;
            while (q<s.size() && s[q]!=quote) ++q;
            if (q>=s.size()) { if(err)*err="XML 属性值未闭合"; return false; }
            node.attr[key]=decodeEntities(s.substr(b,q-b)); ++q;
        }
        stack.back()->children.push_back(node);
        if (!selfClose) stack.push_back(&stack.back()->children.back());
        i=q;
    }
    if (stack.size()!=1) { if(err)*err="XML 节点未闭合"; return false; }
    return true;
}

std::string nodeText(const XmlNode* n) {
    if (!n) return std::string();
    return trim(n->text);
}

static uint16_t rd16(const std::vector<unsigned char>& b, size_t p) {
    return (uint16_t)(b[p] | ((uint16_t)b[p+1]<<8));
}
static uint32_t rd32(const std::vector<unsigned char>& b, size_t p) {
    return (uint32_t)b[p] | ((uint32_t)b[p+1]<<8) | ((uint32_t)b[p+2]<<16) | ((uint32_t)b[p+3]<<24);
}

bool readZipBytes(const std::vector<unsigned char>& b,
                  std::vector<ZipEntry>& out, std::string* err) {
    out.clear();
    if (b.size()<22) { if(err)*err="ZIP 文件过小"; return false; }
    size_t start=b.size()>65557?b.size()-65557:0;
    size_t eocd=std::string::npos;
    for (size_t p=b.size()-22; p>=start; --p) {
        if (rd32(b,p)==0x06054b50) { eocd=p; break; }
        if (p==0) break;
    }
    if (eocd==std::string::npos) { if(err)*err="未找到 ZIP 中央目录"; return false; }
    unsigned count=rd16(b,eocd+10);
    size_t cd=rd32(b,eocd+16);
    if (cd+4>b.size()) { if(err)*err="ZIP 中央目录偏移越界"; return false; }
    for (unsigned k=0;k<count;++k) {
        if (cd+46>b.size() || rd32(b,cd)!=0x02014b50) { if(err)*err="ZIP 中央目录损坏"; return false; }
        unsigned method=rd16(b,cd+10);
        uint32_t comp=rd32(b,cd+20), uncomp=rd32(b,cd+24);
        uint16_t nl=rd16(b,cd+28), el=rd16(b,cd+30), cl=rd16(b,cd+32);
        uint32_t loc=rd32(b,cd+42);
        if (cd+46+nl+el+cl>b.size()) { if(err)*err="ZIP 文件名越界"; return false; }
        ZipEntry e;
        e.name.assign((const char*)b.data()+cd+46, nl);
        e.isDir = !e.name.empty() && e.name[e.name.size()-1]=='/';
        if (!e.isDir) {
            if (loc+30>b.size() || rd32(b,loc)!=0x04034b50) { if(err)*err="ZIP 局部头损坏"; return false; }
            size_t lnl=rd16(b,loc+26), lel=rd16(b,loc+28);
            size_t dpos=loc+30+lnl+lel;
            if (dpos+comp>b.size()) { if(err)*err="ZIP 数据越界"; return false; }
            const unsigned char* p=b.data()+dpos;
            if (method==0) e.data.assign(p,p+comp);
            else if (method==8) {
                std::string ze;
                if (!inflateData(p,comp,e.data,true,&ze) || e.data.size()!=uncomp) {
                    if (err) *err="ZIP 解压失败: "+e.name;
                    return false;
                }
            } else { if(err)*err="ZIP 压缩方式不支持: "+std::to_string((int)method); return false; }
        }
        out.push_back(e);
        cd += 46+nl+el+cl;
    }
    return true;
}

bool readZipFile(const std::string& path, std::vector<ZipEntry>& out, std::string* err) {
    std::ifstream f=openMeshFile(path,std::ios::binary);
    if (!f) { if(err)*err="无法打开文件"; return false; }
    std::vector<unsigned char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return readZipBytes(b,out,err);
}

static uint32_t sCrcTable[256];
static void initCrcTable() {
    static bool done=false;
    if (done) return;
    for (uint32_t i=0;i<256;++i) {
        uint32_t c=i;
        for (int k=0;k<8;++k) c=(c&1)?(0xEDB88320u^(c>>1)):(c>>1);
        sCrcTable[i]=c;
    }
    done=true;
}
uint32_t crc32Bytes(const unsigned char* data, size_t n) {
    initCrcTable();
    uint32_t c=0xFFFFFFFFu;
    for (size_t i=0;i<n;++i) c=sCrcTable[(c^data[i])&0xFFu]^(c>>8);
    return c^0xFFFFFFFFu;
}

static void put16(std::vector<unsigned char>& b, uint16_t v) {
    b.push_back((unsigned char)(v&0xFF)); b.push_back((unsigned char)(v>>8));
}
static void put32(std::vector<unsigned char>& b, uint32_t v) {
    for (int i=0;i<4;++i) b.push_back((unsigned char)(v>>(8*i)));
}

bool writeZipStore(const std::string& path, const std::vector<ZipEntry>& entries,
                   std::string* err) {
    struct Central {
        std::string name;
        uint32_t crc, size, offset;
    };
    std::vector<unsigned char> bytes;
    std::vector<Central> central;
    for (size_t i=0;i<entries.size();++i) {
        const ZipEntry& e=entries[i];
        if (e.isDir) continue;
        const std::string& name=e.name;
        if (name.empty() || name.size()>65535) { if(err)*err="ZIP 条目名非法"; return false; }
        uint32_t crc=crc32Bytes(e.data.empty()?0:&e.data[0], e.data.size());
        uint32_t size=(uint32_t)e.data.size();
        uint32_t localOff=(uint32_t)bytes.size();
        // USDZ 要求每个文件的**数据起点** 64 字节对齐；用 local extra field 补齐。
        size_t base=bytes.size()+30+name.size();
        size_t pad=(64-(base%64))%64;
        if (pad>0 && pad<4) pad+=64;             // extra field 至少 4 字节头
        uint16_t extraLen=(uint16_t)pad;
        put32(bytes,0x04034b50u); put16(bytes,20); put16(bytes,0); put16(bytes,0);
        put16(bytes,0); put16(bytes,0);          // time / date
        put32(bytes,crc); put32(bytes,size); put32(bytes,size);
        put16(bytes,(uint16_t)name.size()); put16(bytes,extraLen);
        bytes.insert(bytes.end(),name.begin(),name.end());
        if (extraLen) {
            put16(bytes,0xFFFF); put16(bytes,(uint16_t)(extraLen-4));
            for (size_t k=4;k<extraLen;++k) bytes.push_back(0);
        }
        bytes.insert(bytes.end(),e.data.begin(),e.data.end());
        Central c; c.name=name; c.crc=crc; c.size=size; c.offset=localOff;
        central.push_back(c);
    }
    size_t cdOff=bytes.size();
    for (size_t i=0;i<central.size();++i) {
        const Central& c=central[i];
        put32(bytes,0x02014b50u); put16(bytes,20); put16(bytes,20);
        put16(bytes,0); put16(bytes,0); put16(bytes,0); put16(bytes,0);
        put32(bytes,c.crc); put32(bytes,c.size); put32(bytes,c.size);
        put16(bytes,(uint16_t)c.name.size()); put16(bytes,0); put16(bytes,0);
        put16(bytes,0); put16(bytes,0); put32(bytes,0); put32(bytes,c.offset);
        bytes.insert(bytes.end(),c.name.begin(),c.name.end());
    }
    size_t cdSize=bytes.size()-cdOff;
    put32(bytes,0x06054b50u); put16(bytes,0); put16(bytes,0);
    put16(bytes,(uint16_t)central.size()); put16(bytes,(uint16_t)central.size());
    put32(bytes,(uint32_t)cdSize); put32(bytes,(uint32_t)cdOff); put16(bytes,0);

    std::ofstream f=saveMeshFile(path,std::ios::binary);
    if (!f) { if(err)*err="无法写入 ZIP: "+path; return false; }
    if (!bytes.empty()) f.write((const char*)&bytes[0],(std::streamsize)bytes.size());
    f.close();
    if (!f) { if(err)*err="ZIP 写入失败: "+path; return false; }
    return true;
}

void triangulatePolygon(const std::vector<Vec3>& pts, std::vector<int>& out) {
    out.clear();
    size_t n=pts.size();
    if (n<3) return;
    Vec3 normal(0,0,0);
    for (size_t i=0;i<n;++i) {
        const Vec3& a=pts[i]; const Vec3& b=pts[(i+1)%n];
        normal.x += (a.y-b.y)*(a.z+b.z);
        normal.y += (a.z-b.z)*(a.x+b.x);
        normal.z += (a.x-b.x)*(a.y+b.y);
    }
    // 选取投影平面：去掉法线绝对值最大的分量
    float ax=std::fabs(normal.x), ay=std::fabs(normal.y), az=std::fabs(normal.z);
    int axis=0;
    axis = (ax>=ay && ax>=az) ? 0 : (ay>=az ? 1 : 2);
    std::vector<std::pair<float,float> > p2(n);
    for (size_t i=0;i<n;++i) {
        const Vec3& v=pts[i];
        if (axis==0) p2[i]=std::make_pair(v.y,v.z);
        else if (axis==1) p2[i]=std::make_pair(v.x,v.z);
        else p2[i]=std::make_pair(v.x,v.y);
    }
    std::vector<int> ids(n);
    for (int i=0;i<(int)n;++i) ids[i]=i;
    double area=0;
    for (size_t i=0;i<n;++i) {
        const std::pair<float,float>& a=p2[i]; const std::pair<float,float>& b=p2[(i+1)%n];
        area += (double)a.first*b.second-(double)b.first*a.second;
    }
    // 反向时需要同时翻转 id 映射，否则返回的索引指向错误的原始顶点
    if (area<0) {
        std::reverse(p2.begin(),p2.end());
        std::reverse(ids.begin(),ids.end());
    }

    // 边界上的共线采样点（例如圆柱面的矩形参数域有数百个共线点）会堵死
    // 所有“耳朵”：严格在三角形内部的点才算阻挡，共线点直接剔除。
    std::vector<std::pair<float,float> > compact;
    std::vector<int> compactIds;
    for (size_t i=0;i<p2.size();++i) {
        if (!compact.empty() && std::fabs(compact.back().first-p2[i].first)<1e-9 &&
            std::fabs(compact.back().second-p2[i].second)<1e-9) continue;
        compact.push_back(p2[i]); compactIds.push_back(ids[i]);
    }
    bool changed=true;
    while (changed && compact.size()>3) {
        changed=false;
        for (size_t i=0;i<compact.size();++i) {
            const std::pair<float,float>& a=compact[(i+compact.size()-1)%compact.size()];
            const std::pair<float,float>& b=compact[i];
            const std::pair<float,float>& c=compact[(i+1)%compact.size()];
            double cr=(b.first-a.first)*(c.second-a.second)-(b.second-a.second)*(c.first-a.first);
            double l1=std::hypot((double)b.first-a.first,(double)b.second-a.second);
            double l2=std::hypot((double)c.first-b.first,(double)c.second-b.second);
            double scale=std::max(1.0, std::max(l1,l2));
            if (std::fabs(cr) > 1e-9*scale) continue;
            // 仅剔除同向共线点，保留 180° 折返点（可能是孔的桥接点）
            double dot=(b.first-a.first)*(c.first-b.first)+(b.second-a.second)*(c.second-b.second);
            if (dot <= 0) continue;
            compact.erase(compact.begin()+i);
            compactIds.erase(compactIds.begin()+i);
            changed=true;
            break;
        }
    }
    p2.swap(compact);
    ids.swap(compactIds);
    n=p2.size();
    if (n<3) { out.clear(); return; }

    std::vector<int> rem(n);
    for (int i=0;i<(int)n;++i) rem[i]=i;
    std::vector<int> res;
    int guard=0;
    while (rem.size()>3 && guard++<(int)(n*n)) {
        bool clipped=false;
        for (size_t i=0;i<rem.size();++i) {
            int ip=rem[(i+rem.size()-1)%rem.size()], ic=rem[i], inext=rem[(i+1)%rem.size()];
            const std::pair<float,float>& a=p2[ip]; const std::pair<float,float>& b=p2[ic];
            const std::pair<float,float>& c=p2[inext];
            double cr=(b.first-a.first)*(c.second-a.second)-(b.second-a.second)*(c.first-a.first);
            if (cr<=1e-9) continue;
            bool contains=false;
            for (size_t j=0;j<rem.size();++j) {
                int ij=rem[j];
                if (ij==ip||ij==ic||ij==inext) continue;
                const std::pair<float,float>& q=p2[ij];
                double c1=(b.first-a.first)*(q.second-a.second)-(b.second-a.second)*(q.first-a.first);
                double c2=(c.first-b.first)*(q.second-b.second)-(c.second-b.second)*(q.first-b.first);
                double c3=(a.first-c.first)*(q.second-c.second)-(a.second-c.second)*(q.first-c.first);
                if (c1>1e-9 && c2>1e-9 && c3>1e-9) { contains=true; break; }
            }
            if (contains) continue;
            res.push_back(ids[ip]); res.push_back(ids[ic]); res.push_back(ids[inext]);
            rem.erase(rem.begin()+i); clipped=true; break;
        }
        if (!clipped) break;
    }
    if (rem.size()==3) {
        res.push_back(ids[rem[0]]); res.push_back(ids[rem[1]]); res.push_back(ids[rem[2]]);
    } else if (rem.size() >= 3) {
        // 极少发生的兜底：对已剔除共线点的多边形做扇形三角化
        for (size_t i=1;i+1<rem.size();++i) {
            res.push_back(ids[rem[0]]);
            res.push_back(ids[rem[i]]);
            res.push_back(ids[rem[i+1]]);
        }
    }
    out=res;
}

} // namespace ext
