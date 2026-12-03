// USDZ / USDA / USD 只读加载：USDZ 是 ZIP 容器，从中取出 USDA 文本层解析；
// .usda 与文本 .usd 直接读入。覆盖静态 Mesh 的 points / normals / primvars:st /
// faceVertex* 以及 xformOp 层级变换；USDC 二进制 crate 明确报错，不做假成功。
#include "ext_formats.h"
#include "ext_common.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

static bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() &&
           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

static std::string lowerExt(const std::string& path) {
    size_t slash = path.find_last_of("\\/");
    size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
    std::string e = path.substr(dot + 1);
    for (size_t i = 0; i < e.size(); ++i) e[i] = (char)std::tolower((unsigned char)e[i]);
    return e;
}

// ---------------------------------------------------------------------------
// USDA 轻量词法器
// ---------------------------------------------------------------------------
enum TokKind { TOK_IDENT, TOK_STRING, TOK_NUMBER, TOK_PUNCT, TOK_END };

struct Token {
    TokKind kind;
    std::string text;   // IDENT/PUNCT 原文；STRING 解码后的内容
    double num;         // NUMBER 的值
    Token() : kind(TOK_END), num(0) {}
};

class Lexer {
public:
    explicit Lexer(const std::string& s) : s_(s), p_(0) { next(); }

    const Token& cur() const { return cur_; }
    void advance() { next(); }

private:
    static bool identStart(char c) {
        return std::isalpha((unsigned char)c) || c == '_';
    }
    static bool identChar(char c) {
        return std::isalnum((unsigned char)c) || c == '_' || c == ':';
    }
    static bool numStart(char c) {
        return std::isdigit((unsigned char)c) || c == '-' || c == '+' || c == '.';
    }

    void next() {
        for (;;) {
            while (p_ < s_.size() && (unsigned char)s_[p_] <= ' ') ++p_;
            if (p_ < s_.size() && s_[p_] == '#') {
                while (p_ < s_.size() && s_[p_] != '\n' && s_[p_] != '\r') ++p_;
                continue;
            }
            break;
        }
        cur_ = Token();
        if (p_ >= s_.size()) { cur_.kind = TOK_END; return; }

        const char c = s_[p_];
        if (c == '"') { lexString(); return; }
        if (c == '@') { lexDelimited('@'); return; }   // asset path
        if (c == '<') { lexDelimited('>'); return; }   // </path> 引用
        if (identStart(c)) { lexIdent(); return; }
        if (numStart(c)) { lexNumber(); return; }

        cur_.kind = TOK_PUNCT;
        cur_.text.assign(1, c);
        ++p_;
    }

    void lexIdent() {
        size_t b = p_;
        while (p_ < s_.size() && identChar(s_[p_])) ++p_;
        cur_.kind = TOK_IDENT;
        cur_.text = s_.substr(b, p_ - b);
    }

    void lexNumber() {
        char* end = 0;
        double v = std::strtod(s_.c_str() + p_, &end);
        if (end != s_.c_str() + p_) {
            cur_.kind = TOK_NUMBER;
            cur_.num = v;
            p_ = (size_t)(end - s_.c_str());
            return;
        }
        // 例如单独的 '-'：退化为标点，避免吞掉后续 token
        cur_.kind = TOK_PUNCT;
        cur_.text.assign(1, s_[p_++]);
    }

    void lexDelimited(char close) {
        ++p_;
        while (p_ < s_.size() && s_[p_] != close) cur_.text.push_back(s_[p_++]);
        if (p_ < s_.size()) ++p_;
        cur_.kind = TOK_STRING;
    }

    void lexString() {
        // 三引号文本块
        if (p_ + 2 < s_.size() && s_[p_] == '"' && s_[p_ + 1] == '"' && s_[p_ + 2] == '"') {
            p_ += 3;
            while (p_ + 2 < s_.size() &&
                   !(s_[p_] == '"' && s_[p_ + 1] == '"' && s_[p_ + 2] == '"')) {
                cur_.text.push_back(s_[p_++]);
            }
            if (p_ + 2 < s_.size()) p_ += 3;
            cur_.kind = TOK_STRING;
            return;
        }
        ++p_;
        while (p_ < s_.size() && s_[p_] != '"') {
            if (s_[p_] == '\\' && p_ + 1 < s_.size()) {
                ++p_;
                const char e = s_[p_++];
                switch (e) {
                    case 'n': cur_.text.push_back('\n'); break;
                    case 'r': cur_.text.push_back('\r'); break;
                    case 't': cur_.text.push_back('\t'); break;
                    case 'b': cur_.text.push_back('\b'); break;
                    case 'f': cur_.text.push_back('\f'); break;
                    case 'v': cur_.text.push_back('\v'); break;
                    case 'a': cur_.text.push_back('\a'); break;
                    case 'u': // \\uXXXX：非 ASCII 不做完整转码，保留占位
                        if (p_ + 4 <= s_.size()) { p_ += 4; cur_.text.push_back('?'); }
                        break;
                    case 'x': { // \\xNN
                        int val = 0, digits = 0;
                        while (digits < 2 && p_ < s_.size() &&
                               std::isxdigit((unsigned char)s_[p_])) {
                            const char h = s_[p_++];
                            val = val * 16 + (std::isdigit((unsigned char)h) ? h - '0'
                                  : (std::tolower((unsigned char)h) - 'a' + 10));
                            ++digits;
                        }
                        cur_.text.push_back((char)val);
                        break;
                    }
                    default: cur_.text.push_back(e); break;
                }
            } else {
                cur_.text.push_back(s_[p_++]);
            }
        }
        if (p_ < s_.size()) ++p_;
        cur_.kind = TOK_STRING;
    }

    const std::string& s_;
    size_t p_;
    Token cur_;
};

// ---------------------------------------------------------------------------
// 属性值：标量与递归的 [..] / (..)
// ---------------------------------------------------------------------------
struct Value {
    enum Kind { NIL, NUMBER, STRING, ARRAY, TUPLE } kind;
    double number;
    std::string str;
    std::vector<Value> items;
    Value() : kind(NIL), number(0) {}
};

static bool isPunct(const Token& t, const char* s) {
    return t.kind == TOK_PUNCT && t.text == s;
}

static Value parseValue(Lexer& lx) {
    Value v;
    if (isPunct(lx.cur(), "[") || isPunct(lx.cur(), "(")) {
        const bool array = isPunct(lx.cur(), "[");
        const char* close = array ? "]" : ")";
        v.kind = array ? Value::ARRAY : Value::TUPLE;
        lx.advance();
        while (lx.cur().kind != TOK_END && !isPunct(lx.cur(), close)) {
            if (isPunct(lx.cur(), ",")) { lx.advance(); continue; }
            v.items.push_back(parseValue(lx));
        }
        if (isPunct(lx.cur(), close)) lx.advance();
        return v;
    }
    if (lx.cur().kind == TOK_NUMBER) {
        v.kind = Value::NUMBER;
        v.number = lx.cur().num;
        lx.advance();
        return v;
    }
    if (lx.cur().kind == TOK_STRING) {
        v.kind = Value::STRING;
        v.str = lx.cur().text;
        lx.advance();
        return v;
    }
    // None / true / false / 未知引用：消费一个 token 后当作空值
    if (lx.cur().kind != TOK_END) lx.advance();
    return v;
}

static void collectNumbers(const Value& v, std::vector<double>& out) {
    if (v.kind == Value::NUMBER) { out.push_back(v.number); return; }
    for (size_t i = 0; i < v.items.size(); ++i) collectNumbers(v.items[i], out);
}

static void collectStrings(const Value& v, std::vector<std::string>& out) {
    if (v.kind == Value::STRING) { out.push_back(v.str); return; }
    for (size_t i = 0; i < v.items.size(); ++i) collectStrings(v.items[i], out);
}

static void skipBalanced(Lexer& lx, const char* open, const char* close) {
    int depth = 0;
    while (lx.cur().kind != TOK_END) {
        if (isPunct(lx.cur(), open)) {
            ++depth;
        } else if (isPunct(lx.cur(), close)) {
            if (--depth <= 0) { lx.advance(); return; }
        }
        lx.advance();
    }
}

struct Attr {
    std::string type;
    std::string name;
    bool isArray;
    Value value;
    Attr() : isArray(false) {}
};

// 解析 "type name = value"，跳过两侧的 metadata (...)
static bool parseAttr(Lexer& lx, Attr& a) {
    std::vector<std::string> ids;
    while (lx.cur().kind != TOK_END) {
        if (isPunct(lx.cur(), "=")) break;
        if (isPunct(lx.cur(), "{") || isPunct(lx.cur(), "}")) return false;
        if (isPunct(lx.cur(), ";")) { lx.advance(); return false; }
        if (isPunct(lx.cur(), "(")) { skipBalanced(lx, "(", ")"); continue; }
        if (isPunct(lx.cur(), "[")) a.isArray = true;
        if (lx.cur().kind == TOK_IDENT) ids.push_back(lx.cur().text);
        lx.advance();
    }
    if (!isPunct(lx.cur(), "=")) return false;
    lx.advance();
    a.value = parseValue(lx);
    while (isPunct(lx.cur(), "(")) skipBalanced(lx, "(", ")");
    if (isPunct(lx.cur(), ";")) lx.advance();
    if (ids.empty()) return false;

    a.name = ids.back();
    size_t typeIdx = 0;
    if (ids[0] == "uniform" || ids[0] == "varying" ||
        ids[0] == "config" || ids[0] == "dynamic") typeIdx = 1;
    if (typeIdx < ids.size()) a.type = ids[typeIdx];
    return true;
}

// ---------------------------------------------------------------------------
// 矩阵工具
// ---------------------------------------------------------------------------
static Vec3 xformPoint(const Mat4& m, const Vec3& p) {
    return Vec3(m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
                m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
                m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]);
}

static Vec3 xformDir(const Mat4& m, const Vec3& v) {
    return normalize(Vec3(m.m[0] * v.x + m.m[4] * v.y + m.m[8] * v.z,
                          m.m[1] * v.x + m.m[5] * v.y + m.m[9] * v.z,
                          m.m[2] * v.x + m.m[6] * v.y + m.m[10] * v.z));
}

static const double DEG2RAD = 3.14159265358979323846 / 180.0;

static Mat4 rotX(double deg) {
    double r = deg * DEG2RAD, c = std::cos(r), s = std::sin(r);
    Mat4 m;
    m.m[5] = (float)c;  m.m[6] = (float)s;
    m.m[9] = (float)-s; m.m[10] = (float)c;
    return m;
}
static Mat4 rotY(double deg) {
    double r = deg * DEG2RAD, c = std::cos(r), s = std::sin(r);
    Mat4 m;
    m.m[0] = (float)c;  m.m[2] = (float)-s;
    m.m[8] = (float)s;  m.m[10] = (float)c;
    return m;
}
static Mat4 rotZ(double deg) {
    double r = deg * DEG2RAD, c = std::cos(r), s = std::sin(r);
    Mat4 m;
    m.m[0] = (float)c;  m.m[1] = (float)s;
    m.m[4] = (float)-s; m.m[5] = (float)c;
    return m;
}

struct XformOp { std::string name; Mat4 mat; };
struct ScopeState {
    std::vector<XformOp> ops;
    std::vector<std::string> order;  // xformOpOrder（若存在）
};

static bool makeXformOp(const std::string& name, const Value& v, Mat4& out) {
    if (name.compare(0, 8, "xformOp:") != 0) return false;
    size_t colon = name.find(':', 8);
    std::string base = (colon == std::string::npos) ? name.substr(8)
                                                    : name.substr(8, colon - 8);
    std::vector<double> n;
    collectNumbers(v, n);

    if (base == "translate") {
        if (n.size() < 3) return false;
        out = Mat4::translate((float)n[0], (float)n[1], (float)n[2]);
        return true;
    }
    if (base == "scale") {
        if (n.size() == 1) out = Mat4::scale((float)n[0], (float)n[0], (float)n[0]);
        else if (n.size() >= 3) out = Mat4::scale((float)n[0], (float)n[1], (float)n[2]);
        else return false;
        return true;
    }
    if (base == "rotateX" || base == "rotateY" || base == "rotateZ") {
        if (n.empty()) return false;
        out = (base == "rotateX") ? rotX(n[0]) : (base == "rotateY") ? rotY(n[0]) : rotZ(n[0]);
        return true;
    }
    if (base == "rotateXYZ" || base == "rotate") {
        if (n.size() < 3) return false;
        out = rotZ(n[2]) * rotY(n[1]) * rotX(n[0]);
        return true;
    }
    if (base == "transform") {
        std::vector<double> m;
        if (v.kind == Value::TUPLE) {
            for (size_t row = 0; row < v.items.size() && row < 4; ++row) {
                std::vector<double> r;
                collectNumbers(v.items[row], r);
                for (size_t c = 0; c < 4; ++c)
                    m.push_back(c < r.size() ? r[c] : 0.0);
                while (m.size() < (row + 1) * 4) m.push_back(0.0);
            }
        } else {
            collectNumbers(v, m);
        }
        if (m.size() < 16) return false;
        Mat4 r;
        // USD matrix4d 按行给出；Mat4 为列主序，读入时转置
        for (int row = 0; row < 4; ++row)
            for (int col = 0; col < 4; ++col)
                r.m[col * 4 + row] = (float)m[(size_t)row * 4 + (size_t)col];
        out = r;
        return true;
    }
    return false;
}

static Mat4 composeXforms(const ScopeState& st) {
    Mat4 result;
    std::vector<bool> used(st.ops.size(), false);
    if (!st.order.empty()) {
        for (size_t k = 0; k < st.order.size(); ++k) {
            for (size_t i = 0; i < st.ops.size(); ++i) {
                if (!used[i] && st.ops[i].name == st.order[k]) {
                    result = st.ops[i].mat * result;
                    used[i] = true;
                    break;
                }
            }
        }
    }
    for (size_t i = 0; i < st.ops.size(); ++i)
        if (!used[i]) result = st.ops[i].mat * result;
    return result;
}

// ---------------------------------------------------------------------------
// Mesh 数据收集与展开
// ---------------------------------------------------------------------------
struct ParsedMesh {
    Value points, normals, st, stIndices, faceVertexIndices, faceVertexCounts;
};

struct Ctx {
    Mesh& out;
    Vec3 materialColor;
    bool hasMaterialColor;
    int meshCount;
    explicit Ctx(Mesh& m) : out(m), materialColor(1, 1, 1),
                            hasMaterialColor(false), meshCount(0) {}
};

static void collectMeshAttr(ParsedMesh* pm, const Attr& a, bool materialScope, Ctx& ctx) {
    const std::string& n = a.name;
    if (pm) {
        if (n == "points" || n == "primvars:points") pm->points = a.value;
        else if (n == "normals") pm->normals = a.value;
        else if (n == "faceVertexIndices") pm->faceVertexIndices = a.value;
        else if (n == "faceVertexCounts") pm->faceVertexCounts = a.value;
        else if (n == "primvars:st" || n == "primvars:uv" || n == "primvars:texCoord")
            pm->st = a.value;
        else if (n == "primvars:stIndices" || n == "primvars:st:indices" ||
                 n == "primvars:uvIndices" || n == "primvars:uv:indices")
            pm->stIndices = a.value;
    }

    if (materialScope && !ctx.hasMaterialColor &&
        (n == "inputs:diffuse" || n == "inputs:diffuseColor" ||
         n == "diffuse" || n == "diffuseColor")) {
        std::vector<double> c;
        collectNumbers(a.value, c);
        if (c.size() >= 3) {
            ctx.materialColor = Vec3((float)c[0], (float)c[1], (float)c[2]);
            ctx.hasMaterialColor = true;
        }
    }
}

static void emitMesh(const Mat4& world, const ParsedMesh& pm, Ctx& ctx) {
    std::vector<double> pn;
    collectNumbers(pm.points, pn);
    const size_t nVert = pn.size() / 3;
    if (nVert < 3) return;
    std::vector<Vec3> pts(nVert);
    for (size_t i = 0; i < nVert; ++i)
        pts[i] = Vec3((float)pn[i * 3], (float)pn[i * 3 + 1], (float)pn[i * 3 + 2]);

    std::vector<double> in, cn;
    collectNumbers(pm.faceVertexIndices, in);
    collectNumbers(pm.faceVertexCounts, cn);

    // 面列表：优先 faceVertexCounts + faceVertexIndices；缺失 counts 时按三角形展开
    std::vector< std::vector<int> > faces;
    if (!cn.empty()) {
        size_t k = 0;
        for (size_t f = 0; f < cn.size(); ++f) {
            int c = (int)cn[f];
            if (c >= 3 && k + (size_t)c <= in.size()) {
                std::vector<int> face;
                for (int j = 0; j < c; ++j) face.push_back((int)in[k + (size_t)j]);
                faces.push_back(face);
            }
            k += (size_t)(c > 0 ? c : 0);
        }
    } else {
        for (size_t k = 0; k + 2 < in.size(); k += 3) {
            std::vector<int> face;
            for (int j = 0; j < 3; ++j) face.push_back((int)in[k + (size_t)j]);
            faces.push_back(face);
        }
    }
    if (faces.empty()) return;

    std::vector<double> nn, sn, sin_;
    collectNumbers(pm.normals, nn);
    collectNumbers(pm.st, sn);
    collectNumbers(pm.stIndices, sin_);
    const size_t nNor = nn.size() / 3;
    const size_t nSt = sn.size() / 2;
    const bool norPerVertex = (nNor == nVert);
    const bool stPerVertex = (nSt == nVert);
    const bool hasNor = (nNor > 0 && (norPerVertex || nNor >= in.size()));
    const bool hasSt = (nSt > 0 && (stPerVertex || nSt >= in.size()));

    Mesh& out = ctx.out;
    for (size_t f = 0; f < faces.size(); ++f) {
        const std::vector<int>& face = faces[f];
        bool valid = true;
        std::vector<Vec3> fp;
        for (size_t j = 0; j < face.size(); ++j) {
            if (face[j] < 0 || (size_t)face[j] >= nVert) { valid = false; break; }
            fp.push_back(pts[(size_t)face[j]]);
        }
        if (!valid) continue;

        std::vector<int> tris;
        ext::triangulatePolygon(fp, tris);
        if (tris.empty()) continue;

        // faceVertexIndices 中本面的起始位置，供 faceVarying 数据寻址
        size_t faceStart = 0;
        if (!cn.empty()) {
            for (size_t prev = 0; prev < f; ++prev)
                faceStart += (size_t)(cn[prev] > 0 ? cn[prev] : 0);
        } else {
            faceStart = f * 3;
        }

        for (size_t t = 0; t + 2 < tris.size(); t += 3) {
            for (int k = 0; k < 3; ++k) {
                const int local = tris[t + (size_t)k];
                if (local < 0 || (size_t)local >= face.size()) continue;
                const int vi = face[(size_t)local];
                out.pos.push_back(xformPoint(world, pts[(size_t)vi]));

                if (hasNor) {
                    size_t ni = norPerVertex ? (size_t)vi : faceStart + (size_t)local;
                    if (ni < nNor) {
                        Vec3 n((float)nn[ni * 3], (float)nn[ni * 3 + 1], (float)nn[ni * 3 + 2]);
                        out.nor.push_back(xformDir(world, n));
                    } else {
                        out.nor.push_back(Vec3(0, 0, 1));
                    }
                }

                if (hasSt) {
                    size_t si = 0;
                    if (!sin_.empty()) {
                        size_t ci = faceStart + (size_t)local;
                        si = (ci < sin_.size()) ? (size_t)sin_[ci] : 0;
                    } else {
                        si = stPerVertex ? (size_t)vi : faceStart + (size_t)local;
                    }
                    if (si < nSt) out.uv.push_back(Vec2((float)sn[si * 2], (float)sn[si * 2 + 1]));
                    else out.uv.push_back(Vec2(0, 0));
                }

                if (ctx.hasMaterialColor) out.col.push_back(ctx.materialColor);
                out.idx.push_back((uint32_t)out.pos.size() - 1);
            }
        }
    }
    if (!out.idx.empty()) ++ctx.meshCount;
}

// ---------------------------------------------------------------------------
// 递归 prim / scope 解析
// ---------------------------------------------------------------------------
static Mat4 parseScope(Lexer& lx, const Mat4& parentWorld, bool materialScope,
                       ParsedMesh* mesh, Ctx& ctx, int depth);

static void parsePrim(Lexer& lx, const Mat4& parentWorld, Ctx& ctx, int depth) {
    lx.advance();  // def / over / class / abstract
    std::string type;
    if (lx.cur().kind == TOK_IDENT) { type = lx.cur().text; lx.advance(); }
    if (lx.cur().kind == TOK_STRING) lx.advance();  // prim 名称
    while (isPunct(lx.cur(), ":")) {               // ": </path>" 继承/变体后缀
        lx.advance();
        if (lx.cur().kind == TOK_STRING) lx.advance();
    }
    while (isPunct(lx.cur(), "(")) skipBalanced(lx, "(", ")");  // metadata / 变体选择

    if (isPunct(lx.cur(), "=")) {  // instance：= </path>
        lx.advance();
        parseValue(lx);
        while (isPunct(lx.cur(), "(")) skipBalanced(lx, "(", ")");
        if (isPunct(lx.cur(), ";")) lx.advance();
        return;
    }
    if (!isPunct(lx.cur(), "{")) {
        while (lx.cur().kind != TOK_END &&
               !isPunct(lx.cur(), ";") && !isPunct(lx.cur(), "}")) {
            if (isPunct(lx.cur(), "{")) { skipBalanced(lx, "{", "}"); break; }
            lx.advance();
        }
        if (isPunct(lx.cur(), ";")) lx.advance();
        return;
    }
    lx.advance();  // 吃掉 '{'

    ParsedMesh pm;
    const bool isMesh = (type == "Mesh");
    const bool isMaterial = (type == "Material" || type == "Shader");
    Mat4 local = depth < 64 ? parseScope(lx, parentWorld, isMaterial,
                                         isMesh ? &pm : 0, ctx, depth + 1)
                            : Mat4();
    if (isMesh) emitMesh(parentWorld * local, pm, ctx);
}

static Mat4 parseScope(Lexer& lx, const Mat4& parentWorld, bool materialScope,
                       ParsedMesh* mesh, Ctx& ctx, int depth) {
    ScopeState st;
    while (lx.cur().kind != TOK_END) {
        if (isPunct(lx.cur(), "}")) { lx.advance(); break; }
        if (isPunct(lx.cur(), "{")) { skipBalanced(lx, "{", "}"); continue; }

        if (lx.cur().kind == TOK_IDENT &&
            (lx.cur().text == "def" || lx.cur().text == "over" ||
             lx.cur().text == "class" || lx.cur().text == "abstract")) {
            // 子 prim 继承当前已声明的 xformOp（USD 文件通常先写属性后写子 prim）
            parsePrim(lx, parentWorld * composeXforms(st), ctx, depth);
            continue;
        }
        if (lx.cur().kind == TOK_IDENT && lx.cur().text == "variant") {
            lx.advance();
            if (lx.cur().kind == TOK_STRING) lx.advance();
            if (isPunct(lx.cur(), "{")) parseScope(lx, parentWorld, false, 0, ctx, depth + 1);
            continue;
        }

        Attr a;
        if (!parseAttr(lx, a)) {
            if (lx.cur().kind != TOK_END &&
                !isPunct(lx.cur(), "}")) lx.advance();  // 防死循环
            continue;
        }
        if (a.name == "xformOpOrder") {
            std::vector<std::string> order;
            collectStrings(a.value, order);
            st.order.insert(st.order.end(), order.begin(), order.end());
        } else if (a.name.compare(0, 8, "xformOp:") == 0) {
            Mat4 op;
            if (makeXformOp(a.name, a.value, op)) {
                XformOp xo;
                xo.name = a.name;
                xo.mat = op;
                st.ops.push_back(xo);
            }
        }
        collectMeshAttr(mesh, a, materialScope, ctx);
    }
    return composeXforms(st);
}

// ---------------------------------------------------------------------------
// 文本入口
// ---------------------------------------------------------------------------
static bool looksBinary(const std::vector<char>& text) {
    if (text.size() >= 8 &&
        std::string(text.begin(), text.begin() + 8) == "PXR-USDC") return true;
    for (size_t i = 0; i < text.size() && i < 4096; ++i)
        if (text[i] == '\0') return true;
    return false;
}

static bool parseUSDA(const std::vector<char>& bytes, Mesh& out, std::string* err) {
    if (looksBinary(bytes)) {
        if (err) *err = "USDA 文本层缺失：当前仅支持 USDA 文本层，USDC 二进制层暂不支持";
        return false;
    }
    std::string text(bytes.begin(), bytes.end());
    Lexer lx(text);
    Ctx ctx(out);
    // 顶层 scope（#usda 1.0 头部的 (...) 由 parseAttr/skip 处理）
    while (lx.cur().kind != TOK_END) {
        if (lx.cur().kind == TOK_IDENT &&
            (lx.cur().text == "def" || lx.cur().text == "over" ||
             lx.cur().text == "class" || lx.cur().text == "abstract")) {
            parsePrim(lx, Mat4(), ctx, 0);
            continue;
        }
        if (isPunct(lx.cur(), "(")) { skipBalanced(lx, "(", ")"); continue; }
        lx.advance();
    }

    if (ctx.meshCount == 0 || out.idx.empty()) {
        if (err) *err = "USD 文件中没有找到有效的 Mesh 面数据";
        return false;
    }
    if (out.nor.size() != out.pos.size()) out.nor.clear();
    if (out.nor.empty()) out.computeNormals();
    if (out.uv.size() != out.pos.size()) out.uv.clear();
    if (out.col.size() != out.pos.size()) out.col.clear();
    out.name = "USD Mesh";
    return true;
}

} // namespace

// USDA 阶段元数据：metersPerUnit / upAxis（assimp 同样在根节点处理）。
static void readUsdStageMetadata(const std::vector<char>& bytes, double& scale, int& upAxis) {
    std::string text(bytes.begin(), bytes.end());
    size_t p=text.find("metersPerUnit");
    if (p!=std::string::npos) {
        size_t eq=text.find('=',p);
        if (eq!=std::string::npos && eq-p<64) {
            double v=std::strtod(text.c_str()+eq+1,0);
            if (std::isfinite(v) && v>1e-9) scale=v;
        }
    }
    p=text.find("upAxis");
    if (p!=std::string::npos) {
        size_t q=text.find('"',p);
        if (q!=std::string::npos && q-p<32) {
            char axis=(char)std::toupper((unsigned char)text[q+1]);
            if (axis=='Z') upAxis=2;
            else if (axis=='X') upAxis=0;
        }
    }
}

static void applyUsdStageTransform(Mesh& mesh, double scale, int upAxis) {
    if (std::fabs(scale-1.0)<1e-9 && upAxis==1) return;
    for (size_t i=0;i<mesh.pos.size();++i) {
        Vec3 p=mesh.pos[i];
        if (upAxis==2) p=Vec3(p.x,p.z,-p.y);
        else if (upAxis==0) p=Vec3(-p.y,p.x,p.z);
        mesh.pos[i]=p*(float)scale;
        if (i<mesh.nor.size()) {
            Vec3 n=mesh.nor[i];
            if (upAxis==2) n=Vec3(n.x,n.z,-n.y);
            else if (upAxis==0) n=Vec3(-n.y,n.x,n.z);
            mesh.nor[i]=n;
        }
    }
}

bool loadUSDZ(const std::string& path, Mesh& out, std::string* err) {
    out.clear();
    const std::string ext = lowerExt(path);

    std::vector<char> bytes;
    if (ext == "usdz") {
        std::vector<ext::ZipEntry> entries;
        if (!ext::readZipFile(path, entries, err)) return false;

        const ext::ZipEntry* chosen = 0;
        bool hasUsdc = false;
        for (size_t i = 0; i < entries.size(); ++i) {
            const ext::ZipEntry& e = entries[i];
            if (e.isDir) continue;
            const std::string name = ext::lower(e.name);
            if (endsWith(name, ".usda")) { chosen = &e; break; }
            if (endsWith(name, ".usdc")) hasUsdc = true;
        }
        if (!chosen) {
            for (size_t i = 0; i < entries.size(); ++i) {
                const ext::ZipEntry& e = entries[i];
                if (e.isDir) continue;
                if (endsWith(ext::lower(e.name), ".usd")) { chosen = &e; break; }
            }
        }
        if (!chosen) {
            if (err) *err = hasUsdc
                ? "USDZ 中仅含 USDC 二进制层：当前仅支持 USDA 文本层，USDC 二进制层暂不支持"
                : "USDZ 中未找到 USDA 文本层（应包含 .usda 或文本 .usd）";
            return false;
        }
        bytes.assign(chosen->data.begin(), chosen->data.end());
    } else if (ext == "usda" || ext == "usd") {
        std::ifstream f = openMeshFile(path, std::ios::binary);
        if (!f) { if (err) *err = "无法打开文件: " + path; return false; }
        bytes.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    } else {
        if (err) *err = "不支持的格式: ." + ext + "（loadUSDZ 仅支持 USDZ / USDA / USD）";
        return false;
    }

    // 二进制 crate 层（魔数 "PXR-USDC"）无法按文本解析，先给出明确原因，
    // 避免用户把解析失败误当成文件损坏。
    if (bytes.size() >= 8 && std::memcmp(&bytes[0], "PXR-USDC", 8) == 0) {
        if (err) *err = ".usd 为 USD 二进制 crate 格式，暂不支持；请另存为 .usda 文本层或打包成 .usdz";
        return false;
    }

    if (!parseUSDA(bytes, out, err)) return false;
    double scale=1.0;
    int upAxis=1;
    readUsdStageMetadata(bytes, scale, upAxis);
    applyUsdStageTransform(out, scale, upAxis);
    return true;
}

// ---------------------------------------------------------------------------
// 导出：USDA 文本层与 USDZ（Store ZIP，第一个条目为 .usda，数据 64 字节对齐）
// ---------------------------------------------------------------------------
static std::string usdNum(float v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.9g", (double)v);
    return buf;
}

static std::string makeUSDA(const Mesh& m) {
    std::string s;
    s += "#usda 1.0\n(\n    defaultPrim = \"Mesh\"\n";
    s += "    upAxis = \"Y\"\n    metersPerUnit = 1\n)\n";
    s += "def Mesh \"Mesh\"\n{\n";
    s += "    point3f[] points = [";
    for (size_t i=0;i<m.pos.size();++i) {
        const Vec3& p=m.pos[i];
        if (i) s += ", ";
        s += "(" + usdNum(p.x) + ", " + usdNum(p.y) + ", " + usdNum(p.z) + ")";
    }
    s += " ]\n";

    // 法线缺失时按当前几何重算，避免导出无光照的空白网格。
    std::vector<Vec3> nor;
    if (m.nor.size()==m.pos.size()) nor=m.nor;
    else { Mesh tmp=m; tmp.computeNormals(); nor=tmp.nor; }
    s += "    normal3f[] normals = [";
    for (size_t i=0;i<nor.size();++i) {
        const Vec3& n=nor[i];
        if (i) s += ", ";
        s += "(" + usdNum(n.x) + ", " + usdNum(n.y) + ", " + usdNum(n.z) + ")";
    }
    s += " ]\n";

    s += "    int[] faceVertexCounts = [";
    for (size_t i=0;i+2<m.idx.size();i+=3) {
        if (i) s += ", ";
        s += "3";
    }
    s += " ]\n";
    s += "    int[] faceVertexIndices = [";
    for (size_t i=0;i<m.idx.size();++i) {
        if (i) s += ", ";
        s += std::to_string((unsigned)m.idx[i]);
    }
    s += " ]\n";

    if (m.hasUV()) {
        s += "    float2[] primvars:st = [";
        for (size_t i=0;i<m.uv.size();++i) {
            if (i) s += ", ";
            s += "(" + usdNum(m.uv[i].x) + ", " + usdNum(m.uv[i].y) + ")";
        }
        s += " ] ( interpolation = \"vertex\" )\n";
    }
    s += "}\n";
    return s;
}

bool saveUSDA(const std::string& path, const Mesh& m, std::string* err) {
    if (m.pos.empty() || m.idx.size()<3) {
        if (err) *err="USD 导出需要至少一个三角面";
        return false;
    }
    for (size_t i=0;i<m.idx.size();++i) {
        if (m.idx[i]>=m.pos.size()) {
            if (err) *err="USD 导出失败：索引越界";
            return false;
        }
    }
    std::string text=makeUSDA(m);
    std::ofstream f=saveMeshFile(path,std::ios::binary);
    if (!f) { if(err) *err="无法写入 USD: "+path; return false; }
    f.write(text.data(),(std::streamsize)text.size());
    f.close();
    if (!f) { if(err) *err="USD 写入失败: "+path; return false; }
    return true;
}

bool saveUSDZ(const std::string& path, const Mesh& m, std::string* err) {
    if (m.pos.empty() || m.idx.size()<3) {
        if (err) *err="USDZ 导出需要至少一个三角面";
        return false;
    }
    std::string text=makeUSDA(m);
    ext::ZipEntry e;
    e.name="mesh.usda";                 // USDZ 规范要求第一个条目是 USD 层
    e.data.assign(text.begin(),text.end());
    std::vector<ext::ZipEntry> entries;
    entries.push_back(e);
    return ext::writeZipStore(path,entries,err);
}
