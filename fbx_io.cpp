// FBX 7.x 只读加载器：二进制与 ASCII 共用一棵轻量节点树。
// 支持的子集：静态 Mesh 几何（Vertices / PolygonVertexIndex / LayerElement*
//   + Model 的 Lcl Translation/Rotation/Scaling 经 Connections 绑定）。
// 不支持：FBX 6.x 及更早版本、骨骼/蒙皮/动画、NURBS/曲线、BlendShape、材质贴图解析。
#include "ext_formats.h"
#include "ext_common.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace {

static void setErr(std::string* err, const std::string& msg) {
    if (err) *err = msg;
}

static uint16_t rd16(const unsigned char* p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t rd32(const unsigned char* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t rd64(const unsigned char* p) {
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}
static float rdFloat(const unsigned char* p) {
    uint32_t u = rd32(p);
    float f = 0.0f;
    std::memcpy(&f, &u, 4);
    return f;
}
static double rdDouble(const unsigned char* p) {
    uint64_t u = rd64(p);
    double d = 0.0;
    std::memcpy(&d, &u, 8);
    return d;
}

// ---------------- 通用节点树 ----------------

struct Prop {
    char type;              // 标量：Y/C/I/F/D/L/S/R；数组：b/i/l/f/d
    bool isArray;
    size_t count;
    int64_t ival;
    double dval;
    std::string sval;
    std::vector<unsigned char> bytes;   // R 原始数据或数组内容（已解压）

    Prop() : type('I'), isArray(false), count(0), ival(0), dval(0.0) {}
};

struct FbxNode {
    std::string name;
    std::vector<Prop> props;
    std::vector<FbxNode> children;
};

static const FbxNode* findChild(const FbxNode& n, const std::string& name) {
    for (size_t i = 0; i < n.children.size(); ++i)
        if (n.children[i].name == name) return &n.children[i];
    return 0;
}

static void collectDescendants(const FbxNode& n, const std::string& name,
                               std::vector<const FbxNode*>& out) {
    if (n.name == name) out.push_back(&n);   // ASCII 的 Connections/Objects 可能就是顶层节点
    for (size_t i = 0; i < n.children.size(); ++i)
        collectDescendants(n.children[i], name, out);
}

static int64_t propInt(const Prop* p, int64_t def = 0) {
    if (!p) return def;
    if (p->type == 'F' || p->type == 'D' || p->type == 'f' || p->type == 'd')
        return (int64_t)p->dval;
    return p->ival;
}
static double propDouble(const Prop* p, double def = 0.0) {
    if (!p) return def;
    if (p->type == 'F' || p->type == 'D' || p->type == 'f' || p->type == 'd')
        return p->dval;
    return (double)p->ival;
}
static std::string propStr(const Prop* p) {
    return p ? p->sval : std::string();
}
// GlobalSettings 的 P 节点：二进制首参是 "P"，ASCII 首参直接是属性名。
static double propNumber(const Prop* p) {
    if (!p) return 0.0;
    if (p->type=='F' || p->type=='D' || p->type=='f' || p->type=='d') return p->dval;
    if (p->type=='Y' || p->type=='I' || p->type=='L' || p->type=='i' || p->type=='l')
        return (double)p->ival;
    return 0.0;
}

static void readGlobalSettings(const std::vector<FbxNode>& roots,
                               double& unitScale, int& upAxis) {
    std::vector<const FbxNode*> settings;
    for (size_t i=0;i<roots.size();++i)
        collectDescendants(roots[i],"GlobalSettings",settings);
    for (size_t i=0;i<settings.size();++i) {
        const FbxNode* props70=findChild(*settings[i],"Properties70");
        if (!props70) continue;
        for (size_t j=0;j<props70->children.size();++j) {
            const FbxNode& p=props70->children[j];
            if (p.name!="P") continue;
            size_t nameAt=p.props.size() && propStr(&p.props[0])=="P" ? 1 : 0;
            if (nameAt>=p.props.size()) continue;
            std::string key=ext::lower(propStr(&p.props[nameAt]));
            double value=0.0;
            bool found=false;
            for (size_t k=nameAt+1;k<p.props.size() && !found;++k) {
                char t=p.props[k].type;
                if (t=='S' || t=='R' || t=='b' || t=='i' || t=='l' || t=='f' || t=='d') {
                    if (t=='i'||t=='l'||t=='f'||t=='d') continue;   // 数组不是标量值
                    continue;
                }
                value=propNumber(&p.props[k]);
                found=(value!=0.0 || p.props[k].ival==0);
            }
            if (!found) continue;
            if (key=="unitscalefactor" && std::isfinite(value) && value>1e-6)
                unitScale=value;
            else if (key=="upaxis" && value>=0 && value<=2)
                upAxis=(int)value;
        }
    }
}

// assimp 的 correctRootTransform 把 FBX 轴元数据作用到根节点；这里直接作用到顶点。
static void applyFbxRootTransform(Mesh& mesh, double unitScale, int upAxis) {
    if (std::fabs(unitScale-1.0)<1e-9 && upAxis==1) return;
    for (size_t i=0;i<mesh.pos.size();++i) {
        Vec3 p=mesh.pos[i];
        if (upAxis==2) p=Vec3(p.x,p.z,-p.y);         // Z-up -> Y-up
        else if (upAxis==0) p=Vec3(-p.y,p.x,p.z);    // X-up -> Y-up
        mesh.pos[i]=p*(float)unitScale;
        if (i<mesh.nor.size()) {
            Vec3 n=mesh.nor[i];
            if (upAxis==2) n=Vec3(n.x,n.z,-n.y);
            else if (upAxis==0) n=Vec3(-n.y,n.x,n.z);
            mesh.nor[i]=n;
        }
    }
}

static const Prop* findArrayProp(const FbxNode& n) {
    for (size_t i = 0; i < n.props.size(); ++i)
        if (n.props[i].isArray) return &n.props[i];
    return 0;
}

static size_t arrayElemSize(char t) {
    switch (t) {
        case 'b': case 'c': return 1;
        case 'i': case 'f': return 4;
        case 'l': case 'd': return 8;
        default: return 0;
    }
}

static bool propToDoubles(const Prop& p, std::vector<double>& out) {
    out.clear();
    if (!p.isArray) return false;
    size_t es = arrayElemSize(p.type);
    if (es == 0 || p.bytes.size() < p.count * es) return false;
    if (p.count == 0) return true;
    out.reserve(p.count);
    const unsigned char* b = &p.bytes[0];
    for (size_t i = 0; i < p.count; ++i) {
        switch (p.type) {
            case 'b': case 'c': out.push_back((double)b[i]); break;
            case 'i': { int32_t v = 0; std::memcpy(&v, b + i * 4, 4); out.push_back((double)v); break; }
            case 'f': out.push_back((double)rdFloat(b + i * 4)); break;
            case 'l': { int64_t v = 0; std::memcpy(&v, b + i * 8, 8); out.push_back((double)v); break; }
            case 'd': out.push_back(rdDouble(b + i * 8)); break;
            default: return false;
        }
    }
    return true;
}

static bool propToInts(const Prop& p, std::vector<int>& out) {
    std::vector<double> d;
    if (!propToDoubles(p, d)) return false;
    out.clear();
    out.reserve(d.size());
    for (size_t i = 0; i < d.size(); ++i) {
        if (d[i] < -2147483647.0 || d[i] > 2147483647.0) return false;
        out.push_back((int)d[i]);
    }
    return true;
}

// ---------------- FBX 7.x 二进制解析 ----------------
// 节点头：版本 < 7500 为 4+4+4+1=13 字节；>= 7500 为 8+8+8+1=25 字节。
// 子节点列表以 13/25 个全零字节的 NULL 记录结尾（FBX 7.x），无 1 字节尾随符。
struct BinReader {
    const std::vector<unsigned char>& b;
    uint32_t version;
    size_t sentinel;
    bool wide;
    std::string* err;

    BinReader(const std::vector<unsigned char>& bytes, uint32_t v, std::string* e)
        : b(bytes), version(v), sentinel(v >= 7500u ? 25u : 13u),
          wide(v >= 7500u), err(e) {}

    size_t headerSize() const { return wide ? 25u : 13u; }

    uint64_t readUInt(size_t& p) const {
        uint64_t v = wide ? rd64(&b[p]) : (uint64_t)rd32(&b[p]);
        p += wide ? 8 : 4;
        return v;
    }

    // 返回 1=读到数组；0=不像数组（调用方按标量处理）；-1=出错
    int tryArray(size_t& p, size_t limit, char t, Prop& out) {
        if (limit < p || limit - p < 12) return 0;
        uint32_t count = rd32(&b[p]);
        uint32_t enc = rd32(&b[p + 4]);
        uint32_t clen = rd32(&b[p + 8]);
        size_t es = arrayElemSize(t);
        if (es == 0 || count == 0 || enc > 1u) return 0;
        if (count > (128u * 1024u * 1024u) / es) return 0;
        size_t rawLen = (size_t)count * es;
        size_t avail = limit - p - 12;
        if (enc == 0u) {
            if (clen != rawLen && clen != 0u) return 0;
            if (rawLen > avail) { setErr(err, "FBX 数组数据越界"); return -1; }
            out.bytes.assign(b.begin() + p + 12, b.begin() + p + 12 + rawLen);
            p += 12 + rawLen;
        } else {
            if (clen == 0u || clen > avail) { setErr(err, "FBX 压缩数组长度越界"); return -1; }
            std::vector<unsigned char> tmp(b.begin() + p + 12, b.begin() + p + 12 + clen);
            std::string ze;
            if (!ext::inflateData(&tmp[0], tmp.size(), out.bytes, false, &ze)) {
                if (!ext::inflateData(&tmp[0], tmp.size(), out.bytes, true, 0)) {
                    setErr(err, "FBX 压缩数组 zlib 解压失败");
                    return -1;
                }
            }
            if (out.bytes.size() < rawLen) { setErr(err, "FBX 压缩数组解压后长度不足"); return -1; }
            p += 12 + clen;
        }
        out.type = t;
        out.isArray = true;
        out.count = count;
        return 1;
    }

    bool readProp(size_t& p, size_t limit, Prop& out) {
        if (p >= limit) { setErr(err, "FBX 属性读取越界"); return false; }
        char t = (char)b[p++];
        if (limit < p) return false;
        out.type = t;
        switch (t) {
            case 'Y': {
                if (limit - p < 2) { setErr(err, "FBX int16 属性越界"); return false; }
                out.ival = (int16_t)rd16(&b[p]); p += 2; return true;
            }
            case 'C': case 'c': {
                if (limit - p < 1) { setErr(err, "FBX bool 属性越界"); return false; }
                out.ival = b[p] ? 1 : 0; p += 1; return true;
            }
            case 'I': {
                if (limit - p < 4) { setErr(err, "FBX int32 属性越界"); return false; }
                out.ival = (int32_t)rd32(&b[p]); p += 4; return true;
            }
            case 'L': {
                if (limit - p < 8) { setErr(err, "FBX int64 属性越界"); return false; }
                out.ival = (int64_t)rd64(&b[p]); p += 8; return true;
            }
            case 'F': {
                if (limit - p < 4) { setErr(err, "FBX float 属性越界"); return false; }
                out.dval = rdFloat(&b[p]); p += 4; return true;
            }
            case 'D': {
                if (limit - p < 8) { setErr(err, "FBX double 属性越界"); return false; }
                out.dval = rdDouble(&b[p]); p += 8; return true;
            }
            case 'S': case 'R': {
                if (limit - p < 4) { setErr(err, "FBX 字符串/二进制属性长度越界"); return false; }
                uint32_t n = rd32(&b[p]); p += 4;
                if (n > limit - p) { setErr(err, "FBX 字符串/二进制属性越界"); return false; }
                if (t == 'S') out.sval.assign((const char*)&b[p], n);
                else out.bytes.assign(b.begin() + p, b.begin() + p + n);
                p += n;
                return true;
            }
            case 'b': case 'i': case 'l': case 'f': case 'd': {
                int r = tryArray(p, limit, t, out);
                if (r == 1) return true;
                if (r == -1) return false;
                // 兼容非标准写法：小写码直接跟标量值时按标量处理
                size_t sz = arrayElemSize(t);
                if (sz == 0 || limit - p < sz) { setErr(err, "FBX 属性类型不支持"); return false; }
                out.type = t;
                if (t == 'f') out.dval = rdFloat(&b[p]);
                else if (t == 'd') out.dval = rdDouble(&b[p]);
                else if (t == 'i') out.ival = (int32_t)rd32(&b[p]);
                else if (t == 'l') out.ival = (int64_t)rd64(&b[p]);
                else out.ival = b[p] ? 1 : 0;
                p += sz;
                return true;
            }
            default:
                setErr(err, std::string("不支持的 FBX 属性类型码: ") + t);
                return false;
        }
    }

    // 读到 NULL 记录时置 isNull=true 并返回 true（已消费 NULL 记录头）
    bool readNode(size_t& p, size_t limit, FbxNode& node, int depth, bool& isNull) {
        isNull = false;
        if (depth > 48) { setErr(err, "FBX 节点嵌套过深（文件损坏）"); return false; }
        size_t hs = headerSize();
        if (p > limit || limit - p < hs) { setErr(err, "FBX 节点头越界（文件损坏）"); return false; }
        uint64_t end = readUInt(p);
        if (end == 0) {
            // NULL 记录：头字段全零，nameLen 亦为 0
            if (limit - p < 1 || b[p] != 0) { setErr(err, "FBX NULL 记录损坏"); return false; }
            p += 1;
            isNull = true;
            return true;
        }
        uint64_t propCount = readUInt(p);
        uint64_t propLen = readUInt(p);
        if (p >= limit) { setErr(err, "FBX 节点名长度缺失"); return false; }
        size_t nameLen = b[p++];
        if (end > b.size() || end < p || (uint64_t)limit < end) {
            setErr(err, "FBX 节点 endOffset 越界（文件损坏）");
            return false;
        }
        if (nameLen > limit - p) { setErr(err, "FBX 节点名越界"); return false; }
        node.name.assign((const char*)&b[p], nameLen);
        p += nameLen;
        if (propLen > (uint64_t)(limit - p) || p + (size_t)propLen > (size_t)end) {
            setErr(err, "FBX 属性列表越界");
            return false;
        }
        if (propCount > propLen) { setErr(err, "FBX 属性数量与属性列表长度不符"); return false; }
        size_t propEnd = p + (size_t)propLen;
        for (uint64_t k = 0; k < propCount; ++k) {
            Prop pr;
            if (!readProp(p, propEnd, pr)) return false;
            node.props.push_back(pr);
        }
        p = propEnd;
        if (p < (size_t)end) {
            size_t childLimit = (size_t)end - sentinel;
            if (childLimit < p) { setErr(err, "FBX 子节点列表越界"); return false; }
            while (p < childLimit) {
                FbxNode child;
                bool null = false;
                if (!readNode(p, childLimit, child, depth + 1, null)) return false;
                if (null) continue;   // 容错：跳过多余的 NULL 记录
                node.children.push_back(child);
            }
            if (p + sentinel > (size_t)end) { setErr(err, "FBX 子节点终止符越界"); return false; }
            for (size_t i = 0; i < sentinel; ++i) {
                if (b[p + i] != 0) { setErr(err, "FBX 子节点终止符损坏"); return false; }
            }
            p += sentinel;
        }
        if (p != (size_t)end) { setErr(err, "FBX 节点长度不一致（文件损坏）"); return false; }
        return true;
    }
};

// ---------------- FBX ASCII 解析 ----------------

enum TokKind { TK_IDENT, TK_STRING, TK_STAR, TK_COLON, TK_COMMA, TK_LBRACE, TK_RBRACE, TK_END };
struct Token {
    TokKind kind;
    std::string text;
};

static bool asciiDelim(unsigned char c) {
    return std::isspace(c) || c == ':' || c == ',' || c == '{' || c == '}' ||
           c == '"' || c == '\'' || c == ';' || c == '*';
}

static std::vector<Token> lexAscii(const std::string& s) {
    std::vector<Token> ts;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = (unsigned char)s[i];
        if (std::isspace(c)) { ++i; continue; }
        if (c == ';' || (c == '/' && i + 1 < s.size() && s[i + 1] == '/')) {
            while (i < s.size() && s[i] != '\n') ++i;
            continue;
        }
        Token t;
        if (c == ':') { t.kind = TK_COLON; t.text = ":"; ++i; }
        else if (c == ',') { t.kind = TK_COMMA; t.text = ","; ++i; }
        else if (c == '{') { t.kind = TK_LBRACE; t.text = "{"; ++i; }
        else if (c == '}') { t.kind = TK_RBRACE; t.text = "}"; ++i; }
        else if (c == '*') { t.kind = TK_STAR; t.text = "*"; ++i; }
        else if (c == '"' || c == '\'') {
            char q = (char)c;
            ++i;
            std::string v;
            while (i < s.size() && s[i] != q) {
                if (s[i] == '\\' && i + 1 < s.size()) {
                    ++i;
                    char d = s[i];
                    if (d == 'n') v += '\n';
                    else if (d == 't') v += '\t';
                    else if (d == 'r') v += '\r';
                    else v += d;
                    ++i;
                } else {
                    v += s[i++];
                }
            }
            if (i < s.size()) ++i;
            t.kind = TK_STRING;
            t.text = v;
        } else {
            size_t a = i;
            while (i < s.size() && !asciiDelim((unsigned char)s[i])) ++i;
            if (i == a) { ++i; continue; } // 忽略无法识别的单个字符
            t.kind = TK_IDENT;
            t.text = s.substr(a, i - a);
        }
        ts.push_back(t);
    }
    Token end;
    end.kind = TK_END;
    ts.push_back(end);
    return ts;
}

struct AsciiParser {
    std::vector<Token> ts;
    size_t p;
    std::string* err;

    explicit AsciiParser(const std::string& s, std::string* e) : ts(lexAscii(s)), p(0), err(e) {}

    bool eof() const { return ts[p].kind == TK_END; }

    bool parseNodes(std::vector<FbxNode>& out, bool untilBrace) {
        while (!eof()) {
            if (ts[p].kind == TK_RBRACE) {
                if (untilBrace) { ++p; return true; }
                ++p; // 顶层多余 }，容错跳过
                continue;
            }
            FbxNode n;
            if (!parseNode(n)) return false;
            out.push_back(n);
        }
        if (untilBrace) { setErr(err, "ASCII FBX 块缺少右花括号"); return false; }
        return true;
    }

    bool parseProp(Prop& out) {
        if (ts[p].kind == TK_STRING) {
            out.type = 'S';
            out.sval = ts[p].text;
            ++p;
            return true;
        }
        if (ts[p].kind == TK_STAR) { ++p; return parseProp(out); }
        if (ts[p].kind == TK_IDENT) {
            std::string v = ts[p].text;
            ++p;
            char* end = 0;
            double d = std::strtod(v.c_str(), &end);
            if (end != v.c_str() && end && *end == '\0') {
                out.type = 'D';
                out.dval = d;
            } else {
                out.type = 'S';
                out.sval = v;
            }
            return true;
        }
        setErr(err, "ASCII FBX 属性值无法解析");
        return false;
    }

    // ASCII 中数组写作 `a: 1,2,3`；折叠为父节点的一个数组属性。
    void collapseArrays(FbxNode& n) {
        size_t w = 0;
        for (size_t i = 0; i < n.children.size(); ++i) {
            FbxNode c = n.children[i];
            if (c.name == "a" && !c.props.empty()) {
                bool allNum = true;
                for (size_t j = 0; j < c.props.size(); ++j)
                    if (c.props[j].type == 'S') { allNum = false; break; }
                if (allNum) {
                    Prop arr;
                    arr.type = 'd';
                    arr.isArray = true;
                    arr.count = c.props.size();
                    arr.bytes.resize(arr.count * 8);
                    for (size_t j = 0; j < arr.count; ++j) {
                        double v = propDouble(&c.props[j], 0.0);
                        std::memcpy(&arr.bytes[j * 8], &v, 8);
                    }
                    n.props.push_back(arr);
                    continue;
                }
            }
            n.children[w++] = c;
        }
        n.children.resize(w);
    }

    bool parseNode(FbxNode& n) {
        if (ts[p].kind != TK_IDENT && ts[p].kind != TK_STRING) {
            setErr(err, "ASCII FBX 节点名缺失");
            return false;
        }
        n.name = ts[p].text;
        ++p;
        if (ts[p].kind != TK_COLON) {
            setErr(err, "ASCII FBX 节点名后缺少 ':'");
            return false;
        }
        ++p;
        while (!eof()) {
            TokKind k = ts[p].kind;
            if (k == TK_LBRACE || k == TK_RBRACE) break;
            if (k == TK_STAR) { ++p; continue; } // *N 数组长度标记
            if ((k == TK_IDENT || k == TK_STRING) && p + 1 < ts.size() &&
                ts[p + 1].kind == TK_COLON) break; // 下一个节点
            Prop pr;
            if (!parseProp(pr)) return false;
            n.props.push_back(pr);
            if (ts[p].kind == TK_COMMA) ++p;
        }
        if (ts[p].kind == TK_LBRACE) {
            ++p;
            if (!parseNodes(n.children, true)) return false;
        }
        collapseArrays(n);
        return true;
    }
};

// ---------------- 映射 / 变换 / 几何 ----------------

static std::string normalizeMapping(const std::string& s) {
    std::string m = ext::lower(s);
    if (m.find("polygonvertex") != std::string::npos) return "bypolygonvertex";
    if (m.find("vertice") != std::string::npos || m.find("controlpoint") != std::string::npos ||
        m.find("vertex") != std::string::npos) return "byvertex";
    if (m.find("polygon") != std::string::npos) return "bypolygon";
    if (m.find("all") != std::string::npos) return "allsame";
    return m.empty() ? "bypolygonvertex" : m;
}

struct LayerData {
    bool valid;
    std::string mapping;
    std::string reference;
    std::vector<double> data;
    std::vector<int> indices;
    int stride;
    LayerData() : valid(false), mapping("bypolygonvertex"), reference("direct"), stride(1) {}
};

static LayerData readLayer(const FbxNode* node, const char* dataName,
                           const char* indexName, int stride) {
    LayerData ld;
    if (!node) return ld;
    ld.stride = stride;
    const FbxNode* m = findChild(*node, "MappingInformationType");
    if (m && !m->props.empty()) ld.mapping = normalizeMapping(propStr(&m->props[0]));
    const FbxNode* r = findChild(*node, "ReferenceInformationType");
    if (r && !r->props.empty()) {
        std::string ref = ext::lower(propStr(&r->props[0]));
        ld.reference = ref.find("index") != std::string::npos ? "indextodirect" : "direct";
    }
    const FbxNode* d = findChild(*node, dataName);
    if (!d) return ld;
    const Prop* dp = findArrayProp(*d);
    if (!dp || !propToDoubles(*dp, ld.data)) return ld;
    if (ld.data.empty() || ld.data.size() % (size_t)stride != 0) return ld;
    if (ld.reference == "indextodirect") {
        const FbxNode* idx = indexName ? findChild(*node, indexName) : 0;
        if (idx) {
            const Prop* ip = findArrayProp(*idx);
            if (ip) propToInts(*ip, ld.indices);
        }
    }
    ld.valid = true;
    return ld;
}

static int layerLookup(const LayerData& ld, int corner, int vert, int poly) {
    if (!ld.valid) return -1;
    size_t maxIndex = ld.data.size() / (size_t)ld.stride;
    int idx = 0;
    if (ld.mapping == "bypolygonvertex") idx = corner;
    else if (ld.mapping == "byvertex") idx = vert;
    else if (ld.mapping == "bypolygon") idx = poly;
    else if (ld.mapping == "allsame") idx = 0;
    else idx = corner;
    if (ld.reference == "indextodirect") {
        if (idx < 0 || (size_t)idx >= ld.indices.size()) return -1;
        idx = ld.indices[idx];
    }
    if (idx < 0 || (size_t)idx >= maxIndex) return -1;
    return idx;
}

static Vec3 transformPoint(const Vec3& p, const Mat4& m) {
    return Vec3(m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
                m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
                m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]);
}

static Mat4 eulerXYZ(const Vec3& deg) {
    double rx = deg.x * 3.14159265358979323846 / 180.0;
    double ry = deg.y * 3.14159265358979323846 / 180.0;
    double rz = deg.z * 3.14159265358979323846 / 180.0;
    float cx = (float)std::cos(rx), sx = (float)std::sin(rx);
    float cy = (float)std::cos(ry), sy = (float)std::sin(ry);
    float cz = (float)std::cos(rz), sz = (float)std::sin(rz);
    Mat4 Rx, Ry, Rz;
    Rx.m[0] = 1.0f; Rx.m[5] = cx; Rx.m[6] = sx; Rx.m[9] = -sx; Rx.m[10] = cx;
    Ry.m[0] = cy; Ry.m[2] = -sy; Ry.m[5] = 1.0f; Ry.m[8] = sy; Ry.m[10] = cy;
    Rz.m[0] = cz; Rz.m[1] = sz; Rz.m[4] = -sz; Rz.m[5] = cz; Rz.m[10] = 1.0f;
    return Rz * Ry * Rx;   // 依次绕 X、Y、Z（外部 XYZ 顺序）
}

static Mat4 modelTransform(const FbxNode& model, bool& ok) {
    Mat4 identity;
    ok = false;
    const FbxNode* p70 = findChild(model, "Properties70");
    if (!p70) return identity;
    Vec3 t(0.0f, 0.0f, 0.0f), r(0.0f, 0.0f, 0.0f), s(1.0f, 1.0f, 1.0f);
    for (size_t i = 0; i < p70->children.size(); ++i) {
        const FbxNode& p = p70->children[i];
        if (p.name != "P" || p.props.size() < 5) continue;
        std::string name = propStr(&p.props[0]);
        if (name == "Lcl Translation") {
            t = Vec3((float)propDouble(&p.props[4]), (float)propDouble(&p.props[5]),
                     (float)propDouble(&p.props[6]));
            ok = true;
        } else if (name == "Lcl Rotation") {
            r = Vec3((float)propDouble(&p.props[4]), (float)propDouble(&p.props[5]),
                     (float)propDouble(&p.props[6]));
            ok = true;
        } else if (name == "Lcl Scaling") {
            s = Vec3((float)propDouble(&p.props[4]), (float)propDouble(&p.props[5]),
                     (float)propDouble(&p.props[6]));
            ok = true;
        }
    }
    if (!ok) return identity;
    if (std::getenv("FBX_DEBUG"))
        std::fprintf(stderr, "FBX_DEBUG model %lld t=(%.3f,%.3f,%.3f) r=(%.3f,%.3f,%.3f) s=(%.3f,%.3f,%.3f)\n",
                     (long long)propInt(&model.props[0]), t.x,t.y,t.z, r.x,r.y,r.z, s.x,s.y,s.z);
    return Mat4::translate(t.x, t.y, t.z) * eulerXYZ(r) * Mat4::scale(s.x, s.y, s.z);
}

static bool buildGeometry(const FbxNode& geom, const Mat4* xform, Mesh& mesh, std::string* err) {
    const FbxNode* vNode = findChild(geom, "Vertices");
    const FbxNode* iNode = findChild(geom, "PolygonVertexIndex");
    if (!vNode || !iNode) {
        setErr(err, "FBX Geometry 缺少 Vertices/PolygonVertexIndex"
                    "（不支持 NURBS / 曲线 / BlendShape 等子集）");
        return false;
    }
    const Prop* vp = findArrayProp(*vNode);
    const Prop* ip = findArrayProp(*iNode);
    std::vector<double> vv;
    std::vector<int> iv;
    if (!vp || !propToDoubles(*vp, vv) || !ip || !propToInts(*ip, iv)) {
        setErr(err, "FBX 几何数组类型不支持或读取失败");
        return false;
    }
    if (vv.size() < 3 || vv.size() % 3 != 0) {
        setErr(err, "FBX Vertices 数组长度不是 3 的倍数");
        return false;
    }
    if (iv.empty()) {
        setErr(err, "FBX PolygonVertexIndex 为空");
        return false;
    }

    std::vector<Vec3> srcPos;
    srcPos.reserve(vv.size() / 3);
    for (size_t i = 0; i < vv.size(); i += 3) {
        Vec3 p((float)vv[i], (float)vv[i + 1], (float)vv[i + 2]);
        if (xform) p = transformPoint(p, *xform);
        srcPos.push_back(p);
    }

    LayerData nor = readLayer(findChild(geom, "LayerElementNormal"), "Normals", "NormalsIndex", 3);
    LayerData uv  = readLayer(findChild(geom, "LayerElementUV"), "UV", "UVIndex", 2);
    LayerData col = readLayer(findChild(geom, "LayerElementColor"), "Colors", "ColorsIndex", 4);

    mesh.pos.clear(); mesh.nor.clear(); mesh.uv.clear(); mesh.col.clear(); mesh.idx.clear();
    mesh.pos.reserve(iv.size());
    bool fullNor = nor.valid, fullUV = uv.valid, fullCol = col.valid;
    int corner = 0, poly = 0;
    std::vector<uint32_t> polyCorners;

    for (size_t i = 0; i < iv.size(); ++i) {
        int raw = iv[i];
        bool last = raw < 0;
        int vi = last ? ~raw : raw;
        if (vi < 0 || (size_t)vi >= srcPos.size()) {
            setErr(err, "FBX 多边形顶点索引越界");
            return false;
        }
        mesh.pos.push_back(srcPos[vi]);

        if (nor.valid) {
            int li = layerLookup(nor, corner, vi, poly);
            if (li < 0) fullNor = false;
            Vec3 n = li < 0 ? Vec3(0.0f, 0.0f, 0.0f)
                : Vec3((float)nor.data[li * 3], (float)nor.data[li * 3 + 1],
                       (float)nor.data[li * 3 + 2]);
            mesh.nor.push_back(n);
        }
        if (uv.valid) {
            int li = layerLookup(uv, corner, vi, poly);
            if (li < 0) fullUV = false;
            Vec2 t = li < 0 ? Vec2(0.0f, 0.0f)
                : Vec2((float)uv.data[li * 2], (float)uv.data[li * 2 + 1]);
            mesh.uv.push_back(t);
        }
        if (col.valid) {
            int li = layerLookup(col, corner, vi, poly);
            if (li < 0) fullCol = false;
            Vec3 c = li < 0 ? Vec3(1.0f, 1.0f, 1.0f)
                : Vec3((float)col.data[li * 4], (float)col.data[li * 4 + 1],
                       (float)col.data[li * 4 + 2]);
            mesh.col.push_back(c);
        }
        polyCorners.push_back((uint32_t)(mesh.pos.size() - 1));
        ++corner;
        if (last) {
            for (size_t j = 1; j + 1 < polyCorners.size(); ++j) {
                mesh.idx.push_back(polyCorners[0]);
                mesh.idx.push_back(polyCorners[j]);
                mesh.idx.push_back(polyCorners[j + 1]);
            }
            polyCorners.clear();
            ++poly;
        }
    }
    if (!polyCorners.empty()) {
        // 末尾多边形缺少负索引终止：容错闭合
        for (size_t j = 1; j + 1 < polyCorners.size(); ++j) {
            mesh.idx.push_back(polyCorners[0]);
            mesh.idx.push_back(polyCorners[j]);
            mesh.idx.push_back(polyCorners[j + 1]);
        }
    }
    if (mesh.idx.empty()) {
        setErr(err, "FBX 中没有可用的三角面（不支持骨骼动画 / NURBS / 线框 / 空几何）");
        return false;
    }
    if (!fullNor || mesh.nor.size() != mesh.pos.size()) mesh.computeNormals();
    if (!fullUV || mesh.uv.size() != mesh.pos.size()) mesh.uv.clear();
    if (!fullCol || mesh.col.size() != mesh.pos.size()) mesh.col.clear();
    return true;
}

} // namespace

bool loadFBX(const std::string& path, Mesh& out, std::string* err) {
    out.clear();
    std::ifstream f = openMeshFile(path, std::ios::binary);
    if (!f) { setErr(err, "无法打开 FBX 文件: " + path); return false; }
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(f)),
                                     std::istreambuf_iterator<char>());
    if (bytes.size() < 27) { setErr(err, "FBX 文件过小（<27 字节），不是有效的 FBX 7.x"); return false; }

    static const char magic[] = "Kaydara FBX Binary  \0\x1a\0";
    bool binary = std::memcmp(&bytes[0], magic, 23) == 0;
    std::vector<FbxNode> roots;

    if (binary) {
        if (bytes[22] != 0) { setErr(err, "不支持大端序 FBX 二进制文件"); return false; }
        uint32_t version = rd32(&bytes[23]);
        if (version < 7000u) {
            setErr(err, "不支持 FBX 6.x 及更早版本（仅支持 FBX 7.x 二进制/ASCII）");
            return false;
        }
        BinReader br(bytes, version, err);
        size_t p = 27;
        bool gotRoot = false;
        while (p < bytes.size() && bytes.size() - p >= br.headerSize()) {
            FbxNode n;
            bool isNull = false;
            if (!br.readNode(p, bytes.size(), n, 0, isNull)) {
                if (gotRoot) break; // 顶层记录之后的 footer 容许忽略
                return false;
            }
            if (isNull) break;
            roots.push_back(n);
            gotRoot = true;
        }
        if (roots.empty()) { setErr(err, "FBX 二进制文件没有顶层节点（文件损坏）"); return false; }
    } else {
        std::string text((const char*)&bytes[0], bytes.size());
        AsciiParser ap(text, err);
        if (!ap.parseNodes(roots, false)) return false;
        if (roots.empty()) { setErr(err, "FBX ASCII 文件为空或未识别到节点"); return false; }
    }

    double unitScale=1.0;
    int upAxis=1;                 // FBX/assimp 默认 Y-up
    readGlobalSettings(roots, unitScale, upAxis);

    std::vector<const FbxNode*> geoms, models, conns;
    for (size_t i = 0; i < roots.size(); ++i) {
        collectDescendants(roots[i], "Geometry", geoms);
        collectDescendants(roots[i], "Model", models);
        collectDescendants(roots[i], "Connections", conns);
    }
    if (geoms.empty()) {
        setErr(err, "FBX 中没有 Geometry 节点（不支持骨骼动画 / NURBS / 空场景）");
        return false;
    }

    std::map<int64_t, const FbxNode*> modelById;
    for (size_t i = 0; i < models.size(); ++i)
        if (!models[i]->props.empty())
            modelById[propInt(&models[i]->props[0])] = models[i];

    std::multimap<int64_t, int64_t> parents;   // child -> parent
    for (size_t i = 0; i < conns.size(); ++i) {
        const FbxNode& c = *conns[i];
        for (size_t j = 0; j < c.children.size(); ++j) {
            const FbxNode& link = c.children[j];
            if (link.name != "C") continue;
            // 二进制：C: "C","OO",child,parent；ASCII：C: "OO",child,parent
            if (link.props.size() >= 4 && propStr(&link.props[0]) == "C" &&
                propStr(&link.props[1]) == "OO") {
                parents.insert(std::make_pair(propInt(&link.props[2]),
                                              propInt(&link.props[3])));
            } else if (link.props.size() >= 3 && propStr(&link.props[0]) == "OO") {
                parents.insert(std::make_pair(propInt(&link.props[1]),
                                              propInt(&link.props[2])));
            }
        }
    }

    Mesh result;
    for (size_t g = 0; g < geoms.size(); ++g) {
        const FbxNode& geom = *geoms[g];
        if (geom.props.size() >= 3) {
            std::string cls = ext::lower(propStr(&geom.props[2]));
            if (!cls.empty() && cls != "mesh") continue; // NURBS / 曲线 / 空对象
        }

        Mat4 xf;
        bool hasXf = false;
        int64_t gid = geom.props.empty() ? 0 : propInt(&geom.props[0]);
        std::vector<int64_t> candidates;
        for (std::multimap<int64_t, int64_t>::iterator it = parents.find(gid);
             it != parents.end() && it->first == gid; ++it) candidates.push_back(it->second);
        for (std::multimap<int64_t, int64_t>::iterator it = parents.begin();
             it != parents.end(); ++it)
            if (it->second == gid) candidates.push_back(it->first); // 兼容反序写法
        // 找到拥有该几何的 Model，再沿父链累乘 Lcl：world = Lcl(root) * ... * Lcl(owner)
        int64_t owner = 0;
        for (size_t k = 0; k < candidates.size(); ++k)
            if (modelById.find(candidates[k]) != modelById.end()) { owner = candidates[k]; break; }
        if (owner) {
            std::vector<int64_t> chain;
            int64_t cur = owner;
            for (int depth = 0; cur != 0 && depth < 32; ++depth) {
                if (modelById.find(cur) == modelById.end()) break;
                if (std::find(chain.begin(), chain.end(), cur) != chain.end()) break;  // 环保护
                chain.push_back(cur);
                // 只沿「子 -> 父」方向前进；反序兼容留给 candidates，否则父子会互相回指成环
                int64_t next = 0;
                for (std::multimap<int64_t, int64_t>::iterator it = parents.find(cur);
                     it != parents.end() && it->first == cur; ++it)
                    if (modelById.find(it->second) != modelById.end()) { next = it->second; break; }
                cur = next;
            }
            Mat4 acc;
            for (int i = (int)chain.size() - 1; i >= 0; --i) {
                bool okLayer = false;
                Mat4 m = modelTransform(*modelById[chain[i]], okLayer);
                if (okLayer) { acc = acc * m; hasXf = true; }
            }
            xf = acc;
            if (std::getenv("FBX_DEBUG"))
                std::fprintf(stderr, "FBX_DEBUG geom %lld owner=%lld chain=%zu m12=%.3f m0=%.3f\n",
                             (long long)gid, (long long)owner, chain.size(), acc.m[12], acc.m[0]);
        }

        Mesh tmp;
        if (!buildGeometry(geom, hasXf ? &xf : 0, tmp, err)) return false;
        if (result.name.empty() && geom.props.size() >= 2)
            result.name = propStr(&geom.props[1]);
        mergeMesh(result, tmp);
    }
    if (result.idx.empty()) {
        setErr(err, "FBX 没有可加载的静态 Mesh（不支持骨骼动画 / NURBS / BlendShape / 空几何）");
        return false;
    }
    applyFbxRootTransform(result, unitScale, upAxis);
    if (result.nor.size()!=result.pos.size()) result.computeNormals();
    out = result;
    return true;
}
