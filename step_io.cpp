#include "ext_formats.h"
#include "ext_common.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

// 最近一次 STEP 加载的「部分成功」警告（未支持曲面 / 环解析失败导致的丢面）。
// 空字符串表示没有丢面。由 mesh_io 的 loadMeshAuto 转交 HUD 显示。
static std::string gStepWarning;
std::string stepLoadWarning() { return gStepWarning; }

static void appendStepWarning(const std::string& msg) {
    if (msg.empty()) return;
    gStepWarning = gStepWarning.empty() ? msg : (gStepWarning + "；" + msg);
}

// 解析 STEP 的长度单位，返回换算到 mm 的系数。
// 只认 LENGTH_UNIT 语义的 SI_UNIT(x,.METRE.) 与 CONVERSION_BASED_UNIT('INCH'...)。
static double stepUnitToMM(const std::string& text) {
    // 先去掉所有空白再匹配：SolidWorks 写 "SI_UNIT ( $, .METRE. )"，
    // EUCLID/OCCT 写 "SI_UNIT(.MILLI.,.METRE.)"，按原文匹配会直接漏掉。
    std::string s;
    s.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        char ch = text[i];
        if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') continue;
        s.push_back((char)std::toupper((unsigned char)ch));
    }

    // 1) 英制优先。CONVERSION_BASED_UNIT('INCH',#54) 是明确的长度单位，
    //    且英制文件里往往同时存在 SI_UNIT($,.METRE.)（角度/其它量），不能被它抢走。
    if (s.find("CONVERSION_BASED_UNIT('INCH'")  != std::string::npos ||
        s.find("CONVERSION_BASED_UNIT(\"INCH\"") != std::string::npos) return 25.4;
    if (s.find("CONVERSION_BASED_UNIT('FOOT'")  != std::string::npos ||
        s.find("CONVERSION_BASED_UNIT(\"FOOT\"") != std::string::npos) return 304.8;
    if (s.find("CONVERSION_BASED_UNIT('MIL'")   != std::string::npos) return 0.0254;

    // 2) SI 前缀，且必须处在 LENGTH_UNIT 语义里（排除面积/体积/角度单位）
    size_t p = 0;
    double fallback = 0.0;
    while ((p = s.find("SI_UNIT(", p)) != std::string::npos) {
        size_t e = s.find(')', p);
        if (e == std::string::npos) break;
        std::string body = s.substr(p + 8, e - p - 8);
        if (body.find(".METRE.") != std::string::npos) {
            double scale = 1000.0;                     // 裸 metre
            if (body.find("MILLI") != std::string::npos) scale = 1.0;
            else if (body.find("CENTI") != std::string::npos) scale = 10.0;
            else if (body.find("DECI")  != std::string::npos) scale = 100.0;
            else if (body.find("MICRO") != std::string::npos) scale = 0.001;
            else if (body.find("KILO")  != std::string::npos) scale = 1000000.0;
            // 前后 160 字符内出现 LENGTH_UNIT 才算长度单位
            size_t w0 = p > 160 ? p - 160 : 0;
            std::string window = s.substr(w0, std::min(s.size() - w0, (e - w0) + 160));
            if (window.find("LENGTH_UNIT") != std::string::npos) return scale;
            if (fallback == 0.0) fallback = scale;
        }
        p = e;
    }
    if (fallback != 0.0) return fallback;
    return 1.0;   // 无单位声明：沿用 mm（与旧夹具一致）
}

// ISO 10303-21 (STEP) 只读加载器。
//
// 支持 AP203/AP214 常见的 B-rep 子集：
//   - 曲面：PLANE / CYLINDRICAL / CONICAL / SPHERICAL / TOROIDAL
//   - 边曲线：优先 PCURVE（LINE / CIRCLE / B_SPLINE_CURVE_WITH_KNOTS）；
//             没有 PCURVE 时（SolidWorks 全部如此）直接采样三维曲线再反投影
//   - 装配：ITEM_DEFINED_TRANSFORMATION + NAUO，支持同一零件多实例
//   - 面：外环 + 任意内环（孔），在参数域三角化后映射回三维
//
// 早期版本只取每条 EDGE_CURVE 的两个端点，圆弧、倒角样条全部退化成直线，
// 且只取第一个 FACE_BOUND 导致中心孔被填实。本版按参数域处理，避免这两类错误。
namespace {

struct StepEntity {
    std::string name;
    std::string args;
    StepEntity() {}
    StepEntity(const std::string& n, const std::string& a) : name(n), args(a) {}
};

typedef std::map<int, StepEntity> EntityMap;

const size_t MAX_FACES     = 2000000;
const size_t MAX_TRIANGLES = 8000000;
const double TWO_PI        = 6.28318530717958647692;
const double PI_VALUE      = 3.14159265358979323846;
const double UV_EPS        = 1e-5;

// ---------- 文本 / 实体扫描 ----------

static std::string upperName(const std::string& s) {
    std::string r(s);
    for (size_t i = 0; i < r.size(); ++i)
        r[i] = (char)std::toupper((unsigned char)r[i]);
    return r;
}

static bool isNameChar(char c) {
    return std::isalnum((unsigned char)c) != 0 || c == '_';
}

static void skipSpace(const std::string& s, size_t& i) {
    while (i < s.size()) {
        if (std::isspace((unsigned char)s[i])) { ++i; continue; }
        if (i + 1 < s.size() && s[i] == '/' && s[i + 1] == '*') {
            size_t e = s.find("*/", i + 2);
            if (e == std::string::npos) { i = s.size(); return; }
            i = e + 2; continue;
        }
        break;
    }
}

// 从位置 k（指向 '('）扫描到匹配的 ')'，返回 ')' 之后的位置。
static bool scanParen(const std::string& s, size_t k, size_t& end) {
    if (k >= s.size() || s[k] != '(') return false;
    int depth = 0;
    bool inStr = false;
    for (size_t i = k; i < s.size(); ++i) {
        char c = s[i];
        if (inStr) {
            if (c == '\'') {
                if (i + 1 < s.size() && s[i + 1] == '\'') { ++i; continue; }
                inStr = false;
            }
            continue;
        }
        if (c == '\'') { inStr = true; continue; }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            size_t e = s.find("*/", i + 2);
            if (e == std::string::npos) return false;
            i = e + 1; continue;
        }
        if (c == '(') ++depth;
        else if (c == ')') {
            --depth;
            if (depth == 0) { end = i + 1; return true; }
        }
    }
    return false;
}

static EntityMap scanEntities(const std::string& s) {
    EntityMap em;
    size_t i = 0;
    while (i < s.size()) {
        size_t h = s.find('#', i);
        if (h == std::string::npos) break;
        size_t j = h + 1;
        if (j >= s.size() || !std::isdigit((unsigned char)s[j])) { i = h + 1; continue; }
        long long id = 0;
        while (j < s.size() && std::isdigit((unsigned char)s[j])) {
            id = id * 10 + (s[j] - '0');
            ++j;
        }
        if (id <= 0 || id > 2147483647LL) { i = j; continue; }
        skipSpace(s, j);
        if (j >= s.size() || s[j] != '=') { i = j; continue; }
        ++j;
        skipSpace(s, j);
        if (j >= s.size() || (s[j] != '(' && !isNameChar(s[j]))) { i = j; continue; }

        size_t nameStart = j;
        std::string name;
        if (s[j] == '(') {
            // 复杂实体：#n = ( A(...) B(...) ); 整体保存，按需提取子实体
            name = "__COMPLEX__";
        } else {
            while (j < s.size() && isNameChar(s[j])) ++j;
            name = upperName(s.substr(nameStart, j - nameStart));
        }
        skipSpace(s, j);
        if (j >= s.size() || s[j] != '(') { i = (j > nameStart ? j : nameStart + 1); continue; }
        size_t end = 0;
        if (!scanParen(s, j, end)) break;
        std::string args = s.substr(j + 1, end - j - 2);
        size_t semi = end;
        skipSpace(s, semi);
        if (semi < s.size() && s[semi] == ';') {
            em[(int)id] = StepEntity(name, args);
            i = semi + 1;
        } else {
            i = end;
        }
    }
    return em;
}

// 按顶层逗号切分（忽略嵌套括号与字符串）
static std::vector<std::string> splitArgs(const std::string& s) {
    std::vector<std::string> r;
    int depth = 0;
    bool inStr = false;
    size_t start = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (inStr) {
            if (c == '\'') {
                if (i + 1 < s.size() && s[i + 1] == '\'') { ++i; continue; }
                inStr = false;
            }
            continue;
        }
        if (c == '\'') { inStr = true; continue; }
        if (c == '(') ++depth;
        else if (c == ')') --depth;
        else if (c == ',' && depth == 0) {
            r.push_back(ext::trim(s.substr(start, i - start)));
            start = i + 1;
        }
    }
    r.push_back(ext::trim(s.substr(start)));
    return r;
}

static int parseRef(const std::string& s) {
    std::string t = ext::trim(s);
    if (t.size() < 2 || t[0] != '#') return -1;
    char* end = 0;
    long v = std::strtol(t.c_str() + 1, &end, 10);
    if (end == t.c_str() + 1 || v <= 0 || v > 2147483647L) return -1;
    while (*end && std::isspace((unsigned char)*end)) ++end;
    return *end ? -1 : (int)v;
}

static void collectRefs(const std::string& s, std::vector<int>& out) {
    size_t i = 0;
    while ((i = s.find('#', i)) != std::string::npos) {
        ++i;
        if (i >= s.size() || !std::isdigit((unsigned char)s[i])) continue;
        long v = 0;
        while (i < s.size() && std::isdigit((unsigned char)s[i])) {
            v = v * 10 + (s[i] - '0');
            ++i;
        }
        if (v > 0 && v <= 2147483647L) out.push_back((int)v);
    }
}

static bool parseRefList(const std::string& s, std::vector<int>& out) {
    out.clear();
    std::string t = ext::trim(s);
    if (t.size() < 2 || t[0] != '(' || t[t.size() - 1] != ')') return false;
    std::vector<std::string> parts = splitArgs(t.substr(1, t.size() - 2));
    for (size_t i = 0; i < parts.size(); ++i) {
        int id = parseRef(parts[i]);
        if (id < 0) return false;
        out.push_back(id);
    }
    return true;
}

static double parseDouble(const std::string& s, bool& ok) {
    char* end = 0;
    double v = std::strtod(ext::trim(s).c_str(), &end);
    while (*end && std::isspace((unsigned char)*end)) ++end;
    ok = (end != s.c_str() && *end == '\0' && std::isfinite(v));
    return v;
}

static bool parseXYZ(const std::string& s, Vec3& v) {
    std::string t = ext::trim(s);
    if (t.size() < 2 || t[0] != '(' || t[t.size() - 1] != ')') return false;
    std::vector<std::string> p = splitArgs(t.substr(1, t.size() - 2));
    if (p.size() < 3) return false;
    double d[3];
    for (int i = 0; i < 3; ++i) {
        bool ok = false;
        d[i] = parseDouble(p[i], ok);
        if (!ok) return false;
    }
    v = Vec3((float)d[0], (float)d[1], (float)d[2]);
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

struct DVec2 {
    double x, y;
    DVec2() : x(0), y(0) {}
    DVec2(double a, double b) : x(a), y(b) {}
    DVec2 operator+(const DVec2& o) const { return DVec2(x+o.x, y+o.y); }
    DVec2 operator-(const DVec2& o) const { return DVec2(x-o.x, y-o.y); }
    DVec2 operator*(double s) const { return DVec2(x*s, y*s); }
};
static double ddot(const DVec2& a, const DVec2& b) { return a.x*b.x + a.y*b.y; }
static double dlen(const DVec2& a) { return std::sqrt(ddot(a,a)); }

static bool parseVec2(const std::string& s, DVec2& v) {
    std::string t = ext::trim(s);
    if (t.size() < 2 || t[0] != '(' || t[t.size() - 1] != ')') return false;
    std::vector<std::string> p = splitArgs(t.substr(1, t.size() - 2));
    if (p.size() < 2) return false;
    bool o1 = false, o2 = false;
    v.x = parseDouble(p[0], o1);
    v.y = parseDouble(p[1], o2);
    return o1 && o2 && std::isfinite(v.x) && std::isfinite(v.y);
}

static const StepEntity* getEntity(const EntityMap& em, int id) {
    if (id < 0) return 0;
    EntityMap::const_iterator it = em.find(id);
    return it == em.end() ? 0 : &it->second;
}

static std::vector<std::string> argsOf(const EntityMap& em, int id) {
    const StepEntity* e = getEntity(em, id);
    return e ? splitArgs(e->args) : std::vector<std::string>();
}

// ---------- 参数曲面 ----------

struct ParamSurface {
    int kind;                 // 0 plane, 1 cylinder, 2 cone, 3 sphere, 4 torus, 5 b-spline
    Vec3 o, x, y, n;          // 放置：n 法线/轴向，x 参考方向，y = n × x
    double r, semiAngle;
    double majorR;            // torus 的主半径（r 为管半径）

    // --- B 样条 / NURBS 曲面（kind == 5）---
    // SolidWorks 写简单实体（度数在 B_SPLINE_SURFACE_WITH_KNOTS 里），
    // AP214/Ultimaker 写复杂实体（度数在 B_SPLINE_SURFACE、节点在 _WITH_KNOTS、
    // 权重在 RATIONAL_B_SPLINE_SURFACE），两条路径最终都落到这里。
    int degU, degV;                        // 次数
    int nU, nV;                            // 控制点数（u 行、v 列）
    std::vector<Vec3> cp;                  // [iu * nV + iv]
    std::vector<double> w;                 // 权重，空表示全 1（非有理）
    std::vector<double> knotU, knotV;      // 已按多重度展开的节点向量
    double u0, u1, v0, v1;                 // 参数域（两端节点）
    bool uClosed, vClosed;
    // 求逆是迭代的，沿同一条边顺序投影时上一次的解是最好的种子；
    // 面网格化时 surf 是局部对象，所以缓存放在结构体里最省事。
    mutable DVec2 lastUV;
    mutable bool hasLastUV;

    ParamSurface()
        : kind(-1), r(0), semiAngle(0), majorR(0),
          degU(0), degV(0), nU(0), nV(0),
          u0(0), u1(1), v0(0), v1(1), uClosed(false), vClosed(false),
          hasLastUV(false) {}
};

// 下面几个实现在文件后半段（B 样条解析要复用 parseKnotData / subEntityArgs）。
static Vec3 xformPoint(const Mat4& m, const Vec3& p);
static bool degenerate3(const Vec3& a, const Vec3& b, const Vec3& c);
static bool subEntityArgs(const std::string& inner, const std::string& name, std::string& out);
static bool assembleBSplineSurface(const EntityMap& em, int degU, int degV,
                                   const std::string& cpsArg,
                                   const std::string& uMultArg, const std::string& vMultArg,
                                   const std::string& uKnotArg, const std::string& vKnotArg,
                                   const std::string* weightsArg, ParamSurface& s);
static bool evalBSplineSurface(const ParamSurface& s, const DVec2& uv,
                               Vec3& pt, Vec3* dU, Vec3* dV);
static DVec2 inverseBSplineSurface(const ParamSurface& s, const Vec3& p);

static bool direction3(const EntityMap& em, int id, Vec3& d) {
    std::vector<std::string> a = argsOf(em, id);
    return a.size() >= 2 && parseXYZ(a[1], d) && length(d) > 1e-8f;
}

static bool point3(const EntityMap& em, int id, Vec3& p) {
    std::vector<std::string> a = argsOf(em, id);
    return a.size() >= 2 && parseXYZ(a[1], p);
}

static bool axis3(const EntityMap& em, int id, Vec3& o, Vec3& x, Vec3& y, Vec3& n) {
    std::vector<std::string> a = argsOf(em, id);
    if (a.size() < 2) return false;
    if (!point3(em, parseRef(a[1]), o)) return false;
    n = Vec3(0,0,1);
    x = Vec3(1,0,0);
    if (a.size() >= 3) direction3(em, parseRef(a[2]), n);
    if (a.size() >= 4) direction3(em, parseRef(a[3]), x);
    n = normalize(n);
    // refDirection 可能不与 axis 正交，投影到平面后再取 y
    x = x - n * dot(x, n);
    if (length(x) < 1e-6f) x = (std::fabs(n.x) < 0.9f ? Vec3(1,0,0) : Vec3(0,1,0)) - n * (std::fabs(n.x) < 0.9f ? n.x : n.y);
    x = normalize(x);
    y = normalize(cross(n, x));
    return true;
}

static bool buildSurface(const EntityMap& em, int id, ParamSurface& s) {
    const StepEntity* e = getEntity(em, id);
    if (!e) return false;
    std::vector<std::string> a = splitArgs(e->args);
    // 复杂实体的参数是若干「子实体(...)」串联，顶层切分只得到 1 段，
    // 不能因为 a.size() < 2 就否掉（B 样条曲面全是这种写法）。
    if (a.size() < 2 && e->name != "__COMPLEX__") return false;
    if (e->name == "PLANE") {
        s.kind = 0;
    } else if (e->name == "CYLINDRICAL_SURFACE") {
        s.kind = 1;
        bool ok = false;
        s.r = parseDouble(a[2], ok);
        if (!ok || s.r <= 0) return false;
    } else if (e->name == "CONICAL_SURFACE") {
        s.kind = 2;
        bool ok1 = false, ok2 = false;
        s.r = parseDouble(a[2], ok1);
        s.semiAngle = parseDouble(a[3], ok2);
        if (!ok1 || !ok2 || s.r < 0 || std::fabs(s.semiAngle) > 1.55) return false;
    } else if (e->name == "SPHERICAL_SURFACE") {
        s.kind = 3;
        bool ok = false;
        s.r = parseDouble(a[2], ok);
        if (!ok || s.r <= 0) return false;
    } else if (e->name == "TOROIDAL_SURFACE") {
        s.kind = 4;
        bool ok1 = false, ok2 = false;
        s.majorR = parseDouble(a[2], ok1);
        s.r      = parseDouble(a[3], ok2);
        if (!ok1 || !ok2 || s.r <= 0 || s.majorR < 0) return false;
    } else if (e->name == "B_SPLINE_SURFACE_WITH_KNOTS") {
        // SolidWorks 的写法：度数、控制点、节点全在同一条简单实体里（13 个参数）
        if (a.size() < 12) return false;
        if (std::getenv("STEP_NO_BSPLINE")) return false;   // 诊断开关：A/B 对比用
        const int dU = (int)std::strtol(a[1].c_str(), 0, 10);
        const int dV = (int)std::strtol(a[2].c_str(), 0, 10);
        s.kind = 5;
        s.uClosed = a.size() > 5 && ext::lower(a[5]).find('t') != std::string::npos;
        s.vClosed = a.size() > 6 && ext::lower(a[6]).find('t') != std::string::npos;
        return assembleBSplineSurface(em, dU, dV, a[3], a[8], a[9], a[10], a[11], 0, s);
    } else if (e->name == "__COMPLEX__") {
        // AP214 常见写法：度数在 B_SPLINE_SURFACE、节点在 _WITH_KNOTS、
        // 权重在 RATIONAL_B_SPLINE_SURFACE，三块拼起来才是一张曲面。
        if (std::getenv("STEP_NO_BSPLINE")) return false;   // 诊断开关：A/B 对比用
        std::string base, knot, rat;
        if (!subEntityArgs(e->args, "B_SPLINE_SURFACE", base)) return false;
        if (!subEntityArgs(e->args, "B_SPLINE_SURFACE_WITH_KNOTS", knot)) return false;
        std::vector<std::string> ba = splitArgs(base);
        std::vector<std::string> ka = splitArgs(knot);
        if (ba.size() < 4 || ka.size() < 4) return false;
        const int dU = (int)std::strtol(ba[0].c_str(), 0, 10);
        const int dV = (int)std::strtol(ba[1].c_str(), 0, 10);
        s.kind = 5;
        s.uClosed = ba.size() > 4 && ext::lower(ba[4]).find('t') != std::string::npos;
        s.vClosed = ba.size() > 5 && ext::lower(ba[5]).find('t') != std::string::npos;
        std::vector<std::string> ra;
        if (subEntityArgs(e->args, "RATIONAL_B_SPLINE_SURFACE", rat)) ra = splitArgs(rat);
        return assembleBSplineSurface(em, dU, dV, ba[2], ka[0], ka[1], ka[2], ka[3],
                                      ra.empty() ? 0 : &ra[0], s);
    } else {
        return false;                    // BEZIER_SURFACE 等仍不支持
    }
    return axis3(em, parseRef(a[1]), s.o, s.x, s.y, s.n);
}

// 参数域 -> 三维。u 为角度（弧度）、v 为沿轴向距离；B 样条直接用 (u,v) 求值。
static Vec3 surfacePoint(const ParamSurface& s, const DVec2& uv) {
    if (s.kind == 5) {
        Vec3 p(s.o);
        evalBSplineSurface(s, uv, p, 0, 0);
        return p;
    }
    double ca = std::cos(uv.x), sa = std::sin(uv.x);
    Vec3 radial = s.x * (float)ca + s.y * (float)sa;
    if (s.kind == 0) return s.o + s.x * (float)uv.x + s.y * (float)uv.y;
    if (s.kind == 3) {                     // 球面：u 经度、v 纬度
        double cv = std::cos(uv.y), sv = std::sin(uv.y);
        return s.o + (radial * (float)(s.r * cv) + s.n * (float)(s.r * sv));
    }
    if (s.kind == 4) {                     // 环面：u 绕主轴、v 绕管心
        double cv = std::cos(uv.y), sv = std::sin(uv.y);
        return s.o + radial * (float)(s.majorR + s.r * cv) + s.n * (float)(s.r * sv);
    }
    double rho = s.r;
    if (s.kind == 2) rho += uv.y * std::tan(s.semiAngle);
    return s.o + radial * (float)rho + s.n * (float)uv.y;
}

// 三维 -> 参数域。hintU 用于解决圆柱/圆锥 seam 的 2π 歧义。
static DVec2 surfaceInverse(const ParamSurface& s, const Vec3& p, double hintU) {
    if (s.kind == 5) return inverseBSplineSurface(s, p);   // 迭代求逆，hintU 不适用
    Vec3 d = p - s.o;
    if (s.kind == 0)
        return DVec2(dot(d, s.x), dot(d, s.y));
    double u = std::atan2(dot(d, s.y), dot(d, s.x));
    if (u < 0) u += TWO_PI;
    if (hintU != 0.0) {
        double k = std::floor((hintU - u) / TWO_PI + 0.5);
        u += k * TWO_PI;
    }
    if (s.kind == 3) {                        // 球面：v 为纬度
        double sv = dot(d, s.n) / (float)s.r;
        if (sv > 1.0) sv = 1.0;
        if (sv < -1.0) sv = -1.0;
        return DVec2(u, std::asin(sv));
    }
    if (s.kind == 4) {                        // 环面：v 为绕管心角度
        double radial = std::sqrt((double)dot(d, s.x) * dot(d, s.x) +
                                  (double)dot(d, s.y) * dot(d, s.y));
        return DVec2(u, std::atan2((double)dot(d, s.n), radial - s.majorR));
    }
    return DVec2(u, dot(d, s.n));
}

// ---------- PCURVE 采样（参数域里的线 / 圆 / B 样条） ----------

struct CurveGeom {
    int kind;                 // 0 line, 1 circle, 2 bspline
    DVec2 origin, dir;        // line
    DVec2 center, ref;        // circle
    double radius;
    int degree;
    std::vector<DVec2> ctrl;
    std::vector<double> weights;
    std::vector<double> knots;
    CurveGeom() : kind(-1), radius(0), degree(0) {}
};

static bool direction2(const EntityMap& em, int id, DVec2& d) {
    const StepEntity* ve = getEntity(em, id);
    if (!ve) return false;
    // LINE 的方向参数是 VECTOR('', DIRECTION, 长度)，不是 DIRECTION 本身
    if (ve->name == "VECTOR") {
        std::vector<std::string> va = splitArgs(ve->args);
        if (va.size() < 2) return false;
        DVec2 unit;
        if (!direction2(em, parseRef(va[1]), unit)) return false;
        bool ok = false;
        double scale = va.size() >= 3 ? parseDouble(va[2], ok) : 1.0;
        d = unit * ((ok && std::fabs(scale) > 1e-9) ? scale : 1.0);
        return true;
    }
    std::vector<std::string> a = splitArgs(ve->args);
    if (a.size() < 2) return false;
    DVec2 v;
    if (!parseVec2(a[1], v)) {
        Vec3 v3;
        if (!parseXYZ(a[1], v3)) return false;
        v = DVec2(v3.x, v3.y);
    }
    double l = dlen(v);
    if (l < 1e-9) return false;
    d = v * (1.0 / l);
    return true;
}

static bool point2(const EntityMap& em, int id, DVec2& p) {
    std::vector<std::string> a = argsOf(em, id);
    return a.size() >= 2 && parseVec2(a[1], p);
}

static bool parseKnotData(const std::vector<std::string>& a, int multPos, int knotPos,
                          int degree, std::vector<double>& knots) {
    if ((int)a.size() <= knotPos) return false;
    std::vector<std::string> knotStr = splitArgs(ext::trim(a[knotPos]).substr(1, ext::trim(a[knotPos]).size()-2));
    std::vector<int> mults;
    if (multPos >= 0 && (int)a.size() > multPos) {
        std::string mt = ext::trim(a[multPos]);
        if (mt.size() >= 2 && mt[0] == '(') {
            std::vector<std::string> ms = splitArgs(mt.substr(1, mt.size()-2));
            for (size_t i = 0; i < ms.size(); ++i) mults.push_back((int)std::strtol(ms[i].c_str(), 0, 10));
        }
    }
    knots.clear();
    for (size_t i = 0; i < knotStr.size(); ++i) {
        bool ok = false;
        double v = parseDouble(knotStr[i], ok);
        if (!ok) return false;
        int m = (i < mults.size() && mults[i] > 0) ? mults[i] : 1;
        for (int k = 0; k < m; ++k) knots.push_back(v);
    }
    return (int)knots.size() >= degree * 2 + 2;
}

// 在复杂实体内部找 "NAME(" 后跟的配对括号内容。
// 注意：SolidWorks 写成 "REPRESENTATION_RELATIONSHIP ('NONE', ...)"，括号前有空格，
// 且 "REPRESENTATION_RELATIONSHIP" 是 "…_WITH_TRANSFORMATION" 的前缀，必须按完整标识符匹配。
static bool subEntityArgs(const std::string& inner, const std::string& name, std::string& out) {
    size_t pos = 0;
    while ((pos = inner.find(name, pos)) != std::string::npos) {
        size_t after = pos + name.size();
        if (after < inner.size() && isNameChar(inner[after])) { pos = after; continue; }
        size_t open = after;
        while (open < inner.size() && (inner[open]==' '||inner[open]=='\t'||
                                      inner[open]=='\n'||inner[open]=='\r')) ++open;
        if (open >= inner.size() || inner[open] != '(') { pos = after; continue; }
        size_t end = 0;
        if (!scanParen(inner, open, end)) { pos = after; continue; }
        out = inner.substr(open + 1, end - open - 2);
        return true;
    }
    return false;
}

// ---------- B 样条 / NURBS 曲面：基函数、求值、迭代求逆、解析 ----------
//
// 两条来源写法不同，但数值上都是 S(u,v) = ΣΣ N_i(u)N_j(v)w_ij P_ij / ΣΣ N_i N_j w_ij：
//   ① SolidWorks 简单实体 B_SPLINE_SURFACE_WITH_KNOTS(name,degU,degV,cps,...,uMult,vMult,uKnot,vKnot,..)
//   ② AP214 复杂实体：B_SPLINE_SURFACE(degU,degV,cps,..) + B_SPLINE_SURFACE_WITH_KNOTS(uMult,vMult,uKnot,vKnot,..)
//      + 可选 RATIONAL_B_SPLINE_SURFACE(weights)
// 这些文件几乎都不写 PCURVE，边界只能先在三维采样再反投影，所以必须能求逆。

// p 次基函数；结果 N[0..n]，非零段只在 span-p..span。
// 采用 NURBS Book A2.2 的局部数组写法：局部第 j 项对应全局 span-p+j。
// （早期版本把局部索引当全局索引用，基函数和不为 1，求值直接失败。）
static void basisFuns(const std::vector<double>& U, int p, int n, double t,
                      std::vector<double>& N) {
    N.assign((size_t)n + 2, 0.0);
    if (p < 0 || (int)U.size() < n + p + 2) return;
    const double lo = U[p], hi = U[n + 1];
    if (t <= lo) t = lo;
    if (t >= hi) t = hi;
    int span = n;
    if (t < hi) {
        for (int i = p; i <= n; ++i)
            if (t >= U[i] && t < U[i + 1]) { span = i; break; }
    }
    std::vector<double> Nloc((size_t)p + 1, 0.0);
    std::vector<double> left((size_t)p + 1, 0.0), right((size_t)p + 1, 0.0);
    Nloc[0] = 1.0;
    for (int j = 1; j <= p; ++j) {
        left[j]  = t - U[span + 1 - j];
        right[j] = U[span + j] - t;
        double saved = 0.0;
        for (int r = 0; r < j; ++r) {
            const double den = right[r + 1] + left[j - r];
            const double tmp = den > 1e-14 ? Nloc[r] / den : 0.0;
            Nloc[r] = saved + right[r + 1] * tmp;
            saved   = left[j - r] * tmp;
        }
        Nloc[j] = saved;
    }
    for (int j = 0; j <= p; ++j) {
        const int idx = span - p + j;
        if (idx >= 0 && idx <= n) N[idx] = Nloc[j];
    }
}

// 基函数及其一阶导（NURBS Book A2.3 的降阶形式）
static void basisDerivs(const std::vector<double>& U, int p, int n, double t,
                        std::vector<double>& N, std::vector<double>& dN) {
    basisFuns(U, p, n, t, N);
    dN.assign((size_t)n + 2, 0.0);
    if (p == 0) return;
    std::vector<double> lower;
    basisFuns(U, p - 1, n, t, lower);
    for (int i = 0; i <= n; ++i) {
        const double d1 = (i + p < (int)U.size()) ? U[i + p] - U[i] : 0.0;
        const double d2 = (i + p + 1 < (int)U.size()) ? U[i + p + 1] - U[i + 1] : 0.0;
        double v = 0.0;
        if (d1 > 1e-14) v += (double)p * lower[i] / d1;
        if (d2 > 1e-14) v -= (double)p * lower[i + 1] / d2;
        dN[i] = v;
    }
}

static bool evalBSplineSurface(const ParamSurface& s, const DVec2& uv,
                               Vec3& pt, Vec3* dU, Vec3* dV) {
    if (s.nU < 2 || s.nV < 2) return false;
    double u = uv.x, v = uv.y;
    if (u < s.u0) u = s.u0;
    if (u > s.u1) u = s.u1;
    if (v < s.v0) v = s.v0;
    if (v > s.v1) v = s.v1;
    std::vector<double> Nu, dNu, Nv, dNv;
    basisDerivs(s.knotU, s.degU, s.nU - 1, u, Nu, dNu);
    basisDerivs(s.knotV, s.degV, s.nV - 1, v, Nv, dNv);
    if ((int)Nu.size() < s.nU || (int)Nv.size() < s.nV) return false;
    const bool rat = !s.w.empty();
    double W = 0.0, WU = 0.0, WV = 0.0;
    Vec3 A(0,0,0), AU(0,0,0), AV(0,0,0);
    for (int i = 0; i < s.nU; ++i) {
        const double bu = Nu[i], dbu = dNu[i];
        for (int j = 0; j < s.nV; ++j) {
            const double bv = Nv[j], dbv = dNv[j];
            if (bu == 0.0 && bv == 0.0) continue;          // 支集外的组合直接跳过
            const size_t k = (size_t)i * (size_t)s.nV + (size_t)j;
            const double w = rat ? s.w[k] : 1.0;
            const double base = bu * bv * w;
            if (base == 0.0 && !dU && !dV) continue;
            const Vec3& P = s.cp[k];
            A = A + P * (float)base;
            W += base;
            if (dU) { const double g = dbu * bv * w; AU = AU + P * (float)g; WU += g; }
            if (dV) { const double g = bu * dbv * w; AV = AV + P * (float)g; WV += g; }
        }
    }
    if (std::fabs(W) < 1e-15) return false;
    pt = A * (float)(1.0 / W);
    if (dU) *dU = (AU - pt * (float)WU) * (float)(1.0 / W);
    if (dV) *dV = (AV - pt * (float)WV) * (float)(1.0 / W);
    return true;
}

// 三维点反投影到参数域：阻尼高斯-牛顿 + 回溯线搜索。
// 这两点都是被真实文件逼出来的：
//  ① 硬把越界的迭代点夹回定义域，会把解永久卡在角点上（ulp 级残差判据也救不回来），
//     所以改成「步长折半直到残差真的下降」；
//  ② 285mm 长的窄条带（u 只有 1mm 宽）条件数很差，加一点 LM 阻尼才稳定。
// 种子优先用上一次的解（沿边顺序投影时几乎一步收敛），残差不够小再粗网格重来。
static DVec2 inverseBSplineSurface(const ParamSurface& s, const Vec3& p) {
    const double uSpan = s.u1 - s.u0, vSpan = s.v1 - s.v0;
    if (!(uSpan > 0) || !(vSpan > 0)) return DVec2(s.u0, s.v0);
    DVec2 uv(s.hasLastUV ? s.lastUV.x : 0.5 * (s.u0 + s.u1),
             s.hasLastUV ? s.lastUV.y : 0.5 * (s.v0 + s.v1));
    const double tol = 1e-4;                       // 单位 mm
    const double maxStep = 0.6 * std::max(uSpan, vSpan);

    for (int attempt = 0; attempt < 2; ++attempt) {
        if (attempt == 1) {                        // 换种子：粗网格找最近点
            const int GU = 9, GV = 9;
            double bestD = 1e300;
            DVec2 best = uv;
            for (int a = 0; a <= GU; ++a)
                for (int b = 0; b <= GV; ++b) {
                    DVec2 q(s.u0 + uSpan * a / GU, s.v0 + vSpan * b / GV);
                    Vec3 S;
                    if (!evalBSplineSurface(s, q, S, 0, 0)) continue;
                    const Vec3 d = S - p;
                    const double dd = dot(d, d);
                    if (dd < bestD) { bestD = dd; best = q; }
                }
            uv = best;
        }
        double prev = 1e300;
        for (int it = 0; it < 40; ++it) {
            Vec3 S, a, b;
            if (!evalBSplineSurface(s, uv, S, &a, &b)) break;
            const Vec3 r = S - p;
            const double res = length(r);
            if (res < tol) { prev = res; break; }
            if (res > prev * 1.000001 && it > 2) break;   // 不再下降，交给下一轮种子
            prev = res;

            const double aa = dot(a, a), ab = dot(a, b), bb = dot(b, b);
            const double ar = dot(a, r), br = dot(b, r);
            const double lambda = 1e-9 * (aa + bb) + 1e-18;   // LM 阻尼
            const double det = (aa + lambda) * (bb + lambda) - ab * ab;
            if (!(std::fabs(det) > 1e-20)) break;
            DVec2 d(((ab * br - (bb + lambda) * ar) / det),
                    ((ab * ar - (aa + lambda) * br) / det));
            const double step = dlen(d);
            if (step > maxStep) d = d * (maxStep / step);

            bool moved = false;
            double t = 1.0;
            for (int ls = 0; ls < 10; ++ls, t *= 0.5) {
                DVec2 cand = uv + d * t;
                if (cand.x < s.u0) cand.x = s.u0;
                if (cand.x > s.u1) cand.x = s.u1;
                if (cand.y < s.v0) cand.y = s.v0;
                if (cand.y > s.v1) cand.y = s.v1;
                Vec3 S2;
                if (!evalBSplineSurface(s, cand, S2, 0, 0)) continue;
                if (length(S2 - p) < res * 0.999) { uv = cand; moved = true; break; }
            }
            if (!moved) break;
            if (std::fabs(d.x) * t < 1e-12 * uSpan && std::fabs(d.y) * t < 1e-12 * vSpan) break;
        }
        Vec3 check;
        if (evalBSplineSurface(s, uv, check, 0, 0) && length(check - p) < tol) break;
    }
    s.lastUV = uv;
    s.hasLastUV = true;
    return uv;
}

// 控制点/权重都是「列表的列表」：((#1,#2),(#3,#4))；也容忍单层平铺。
static bool parseNestedRefRows(const std::string& s, std::vector<std::vector<int> >& rows) {
    rows.clear();
    std::string t = ext::trim(s);
    if (t.size() < 2 || t[0] != '(' || t[t.size()-1] != ')') return false;
    t = t.substr(1, t.size() - 2);
    std::vector<std::string> parts = splitArgs(t);
    for (size_t i = 0; i < parts.size(); ++i) {
        std::string p = ext::trim(parts[i]);
        if (p.empty()) continue;
        std::vector<int> row;
        if (p[0] == '(') {
            if (!parseRefList(p, row)) return false;
        } else {
            int id = parseRef(p);
            if (id < 0) return false;
            row.push_back(id);
        }
        rows.push_back(row);
    }
    return !rows.empty();
}

static bool parseNestedDoubleRows(const std::string& s, std::vector<std::vector<double> >& rows) {
    rows.clear();
    std::string t = ext::trim(s);
    if (t.size() < 2 || t[0] != '(' || t[t.size()-1] != ')') return false;
    t = t.substr(1, t.size() - 2);
    std::vector<std::string> parts = splitArgs(t);
    for (size_t i = 0; i < parts.size(); ++i) {
        std::string p = ext::trim(parts[i]);
        if (p.empty()) continue;
        std::vector<double> row;
        if (p[0] == '(') {
            std::vector<std::string> inner = splitArgs(p.substr(1, p.size() - 2));
            for (size_t k = 0; k < inner.size(); ++k) {
                bool ok = false;
                double v = parseDouble(inner[k], ok);
                if (!ok) return false;
                row.push_back(v);
            }
        } else {
            bool ok = false;
            double v = parseDouble(p, ok);
            if (!ok) return false;
            row.push_back(v);
        }
        rows.push_back(row);
    }
    return !rows.empty();
}

static bool assembleBSplineSurface(const EntityMap& em, int degU, int degV,
                                   const std::string& cpsArg,
                                   const std::string& uMultArg, const std::string& vMultArg,
                                   const std::string& uKnotArg, const std::string& vKnotArg,
                                   const std::string* weightsArg, ParamSurface& s) {
    if (degU < 1 || degU > 9 || degV < 1 || degV > 9) return false;
    std::vector<std::vector<int> > rows;
    if (!parseNestedRefRows(cpsArg, rows)) return false;

    std::vector<std::string> tmp;
    tmp.push_back(uMultArg); tmp.push_back(uKnotArg);
    if (!parseKnotData(tmp, 0, 1, degU, s.knotU)) return false;
    tmp.clear();
    tmp.push_back(vMultArg); tmp.push_back(vKnotArg);
    if (!parseKnotData(tmp, 0, 1, degV, s.knotV)) return false;

    // 控制点数必须与节点向量自洽：knots = nCP + degree + 1
    const int cu = (int)s.knotU.size() - degU - 1;
    const int cv = (int)s.knotV.size() - degV - 1;
    if (cu < 2 || cv < 2) return false;

    std::vector<std::vector<int> > grid;       // grid[u][v]
    const size_t r0 = rows[0].size();
    if ((int)rows.size() == cu && (int)r0 == cv) {
        grid = rows;
    } else if ((int)rows.size() == cv && (int)r0 == cu) {
        grid.assign((size_t)cu, std::vector<int>((size_t)cv, 0));   // 转置
        for (int i = 0; i < cu; ++i)
            for (int j = 0; j < cv; ++j)
                grid[i][j] = rows[(size_t)j][(size_t)i];
    } else if (rows.size() == 1 && (int)r0 == cu * cv) {
        grid.assign((size_t)cu, std::vector<int>((size_t)cv, 0));   // 平铺
        for (int i = 0; i < cu; ++i)
            for (int j = 0; j < cv; ++j)
                grid[i][j] = rows[0][(size_t)i * (size_t)cv + (size_t)j];
    } else {
        if (std::getenv("STEP_DEBUG"))
            std::fprintf(stderr, "STEP_DEBUG bspline: 控制点网 %dx%zu 与节点 %dx%d 不符\n",
                         (int)rows.size(), r0, cu, cv);
        return false;
    }

    s.degU = degU; s.degV = degV;
    s.nU = cu; s.nV = cv;
    s.cp.assign((size_t)cu * (size_t)cv, Vec3(0,0,0));
    for (int i = 0; i < cu; ++i)
        for (int j = 0; j < cv; ++j) {
            Vec3 p;
            if (!point3(em, grid[i][j], p)) return false;
            s.cp[(size_t)i * (size_t)cv + (size_t)j] = p;
        }

    s.w.clear();
    if (weightsArg) {
        std::vector<std::vector<double> > wr;
        if (parseNestedDoubleRows(*weightsArg, wr)) {
            std::vector<std::vector<double> > wg;
            if ((int)wr.size() == cu && (int)wr[0].size() == cv) wg = wr;
            else if ((int)wr.size() == cv && (int)wr[0].size() == cu) {
                // 与控制点同向转置
                wg.assign((size_t)cu, std::vector<double>((size_t)cv, 1.0));
                for (int i = 0; i < cu; ++i)
                    for (int j = 0; j < cv; ++j) wg[i][j] = wr[(size_t)j][(size_t)i];
            } else if (wr.size() == 1 && (int)wr[0].size() == cu * cv) {
                wg.assign((size_t)cu, std::vector<double>((size_t)cv, 1.0));
                for (int i = 0; i < cu; ++i)
                    for (int j = 0; j < cv; ++j) wg[i][j] = wr[0][(size_t)i * (size_t)cv + (size_t)j];
            }
            if (!wg.empty()) {
                s.w.assign((size_t)cu * (size_t)cv, 1.0);
                for (int i = 0; i < cu; ++i)
                    for (int j = 0; j < cv; ++j) {
                        const double v = wg[i][j];
                        s.w[(size_t)i * (size_t)cv + (size_t)j] = (std::fabs(v) > 1e-12) ? v : 1.0;
                    }
            }
        }
    }

    s.u0 = s.knotU[(size_t)degU];
    s.u1 = s.knotU[(size_t)cu];
    s.v0 = s.knotV[(size_t)degV];
    s.v1 = s.knotV[(size_t)cv];
    if (!(s.u1 > s.u0) || !(s.v1 > s.v0)) return false;

    s.o = s.cp[0];                       // B 样条没有 AXIS2_PLACEMENT，o/x/y/n 仅作占位
    s.x = Vec3(1,0,0); s.y = Vec3(0,1,0); s.n = Vec3(0,0,1);
    s.kind = 5;
    s.hasLastUV = false;
    return true;
}

static bool parseCurveGeom(const EntityMap& em, int id, CurveGeom& g) {
    const StepEntity* e = getEntity(em, id);
    if (!e) return false;
    if (e->name == "LINE") {
        std::vector<std::string> a = splitArgs(e->args);
        if (a.size() < 3 || !point2(em, parseRef(a[1]), g.origin)) {
            if (std::getenv("STEP_DEBUG")) std::fprintf(stderr, "STEP_DEBUG LINE %d: 起点解析失败\n", id);
            return false;
        }
        if (!direction2(em, parseRef(a[2]), g.dir)) {
            if (std::getenv("STEP_DEBUG")) std::fprintf(stderr, "STEP_DEBUG LINE %d: 方向解析失败\n", id);
            return false;
        }
        bool ok = false;
        double scale = 1.0;
        if (a.size() >= 4) scale = parseDouble(a[3], ok) && ok ? std::fabs(scale) : 1.0;
        g.kind = 0;
        return true;
    }
    if (e->name == "CIRCLE") {
        std::vector<std::string> a = splitArgs(e->args);
        if (a.size() < 3) return false;
        bool ok = false;
        g.radius = parseDouble(a[2], ok);
        if (!ok || g.radius <= 0) return false;
        std::vector<std::string> pa = argsOf(em, parseRef(a[1]));
        if (pa.size() < 2 || !point2(em, parseRef(pa[1]), g.center)) return false;
        g.ref = DVec2(1,0);
        if (pa.size() >= 3) direction2(em, parseRef(pa[2]), g.ref);
        g.kind = 1;
        return true;
    }
    std::vector<std::string> a;
    bool complex = (e->name == "__COMPLEX__");
    if (complex) {
        std::string sub;
        if (!subEntityArgs(e->args, "B_SPLINE_CURVE_WITH_KNOTS", sub)) return false;
        a = splitArgs(sub);                       // (multiplicities, knots, spec)
        std::string base, rat;
        subEntityArgs(e->args, "B_SPLINE_CURVE", base);
        std::vector<std::string> ba = splitArgs(base);
        if (!ba.empty() && !ba[0].empty()) {
            bool ok = false;
            int d = (int)std::strtol(ba[0].c_str(), 0, 10);
            if (ok || d > 0) g.degree = d;
            if (ba.size() >= 2) {
                std::vector<int> cps;
                parseRefList("(" + ba[1] + ")", cps);
                for (size_t i = 0; i < cps.size(); ++i) {
                    DVec2 p;
                    if (!point2(em, cps[i], p)) return false;
                    g.ctrl.push_back(p);
                }
            }
        }
        if (subEntityArgs(e->args, "RATIONAL_B_SPLINE_CURVE", rat)) {
            std::vector<std::string> ws = splitArgs(rat.substr(1, rat.size()-2));
            for (size_t i = 0; i < ws.size(); ++i) {
                bool ok = false;
                double w = parseDouble(ws[i], ok);
                if (ok) g.weights.push_back(w);
            }
        }
        if (g.ctrl.empty() || !parseKnotData(a, 0, 1, g.degree, g.knots)) return false;
    } else if (e->name == "B_SPLINE_CURVE_WITH_KNOTS") {
        a = splitArgs(e->args);
        if (a.size() < 8) return false;
        g.degree = (int)std::strtol(a[1].c_str(), 0, 10);
        std::vector<int> cps;
        if (!parseRefList(a[2], cps)) return false;
        for (size_t i = 0; i < cps.size(); ++i) {
            DVec2 p;
            if (!point2(em, cps[i], p)) return false;
            g.ctrl.push_back(p);
        }
        if (!parseKnotData(a, 6, 7, g.degree, g.knots)) return false;
    } else {
        return false;
    }
    if (g.degree <= 0 || g.ctrl.empty() || (int)g.ctrl.size() != (int)g.knots.size() - g.degree - 1)
        return false;
    if (g.weights.empty()) g.weights.assign(g.ctrl.size(), 1.0);
    if (g.weights.size() != g.ctrl.size()) return false;
    g.kind = 2;
    return true;
}

static DVec2 evalBSpline(const CurveGeom& g, double t) {
    const int n = (int)g.ctrl.size() - 1;
    const int p = g.degree;
    const double lo = g.knots[p], hi = g.knots[n + 1];
    if (hi <= lo) return g.ctrl[0];
    if (t < lo) t = lo;
    if (t > hi) t = hi;
    // 多留一个槽：k=1 时 i=n 会读 b[n+1]（对应 N_{n+1,0}，边界处为 0）
    std::vector<double> b(n + 2, 0.0);
    for (int i = 0; i <= n; ++i)
        b[i] = (t >= g.knots[i] && (t < g.knots[i+1] || (i == n && t <= g.knots[i+1]))) ? 1.0 : 0.0;
    for (int k = 1; k <= p; ++k) {
        for (int i = n; i >= k; --i) {
            double d1 = g.knots[i+k] - g.knots[i];
            double d2 = g.knots[i+k+1] - g.knots[i+1];
            double c1 = d1 > 1e-15 ? (t - g.knots[i]) / d1 : 0.0;
            double c2 = d2 > 1e-15 ? (g.knots[i+k+1] - t) / d2 : 0.0;
            double right = (i + 1 <= n) ? b[i+1] : 0.0;
            b[i] = c1 * b[i] + c2 * right;
        }
    }
    double sw = 0, sx = 0, sy = 0;
    for (int i = 0; i <= n; ++i) {
        double w = b[i] * g.weights[i];
        sw += w; sx += w * g.ctrl[i].x; sy += w * g.ctrl[i].y;
    }
    if (std::fabs(sw) < 1e-15) return g.ctrl[0];
    return DVec2(sx / sw, sy / sw);
}

// ---------- 无 PCURVE 的边：直接采样三维曲线 ----------
// SolidWorks 等导出器只写三维 EDGE_CURVE，完全不写 PCURVE。若只认 PCURVE，
// 这类文件里每个面都会「无可用环」，整份 STEP 一个三角形都出不来。
// 这里按三维曲线采样，再逐点反投影到曲面 (u,v)，与 PCURVE 路径等价。

struct CurveGeom3 {
    int kind;                       // 0 line, 1 circle, 2 bspline
    Vec3 c, xr, yr, n;              // circle 的放置
    double radius;
    int degree;
    std::vector<Vec3> ctrl;
    std::vector<double> weights, knots;
    CurveGeom3() : kind(-1), radius(0), degree(0) {}
};

static bool parseCurveGeom3(const EntityMap& em, int id, CurveGeom3& g) {
    const StepEntity* e = getEntity(em, id);
    if (!e) return false;
    if (e->name == "LINE") { g.kind = 0; return true; }
    if (e->name == "CIRCLE") {
        std::vector<std::string> a = splitArgs(e->args);
        if (a.size() < 3) return false;
        bool ok = false;
        g.radius = parseDouble(a[2], ok);
        if (!ok || g.radius <= 0) return false;
        if (!axis3(em, parseRef(a[1]), g.c, g.xr, g.yr, g.n)) return false;
        g.kind = 1;
        return true;
    }
    std::vector<std::string> a;
    bool complex = (e->name == "__COMPLEX__");
    if (complex) {
        std::string sub, base, rat;
        if (!subEntityArgs(e->args, "B_SPLINE_CURVE_WITH_KNOTS", sub)) return false;
        a = splitArgs(sub);
        if (!subEntityArgs(e->args, "B_SPLINE_CURVE", base)) return false;
        std::vector<std::string> ba = splitArgs(base);
        if (ba.empty()) return false;
        g.degree = (int)std::strtol(ba[0].c_str(), 0, 10);
        if (ba.size() >= 2) {
            std::vector<int> cps;
            parseRefList("(" + ba[1] + ")", cps);
            for (size_t i = 0; i < cps.size(); ++i) {
                Vec3 p;
                if (!point3(em, cps[i], p)) return false;
                g.ctrl.push_back(p);
            }
        }
        if (subEntityArgs(e->args, "RATIONAL_B_SPLINE_CURVE", rat)) {
            std::vector<std::string> ws = splitArgs(rat.substr(1, rat.size()-2));
            for (size_t i = 0; i < ws.size(); ++i) {
                bool ok = false;
                double w = parseDouble(ws[i], ok);
                if (ok) g.weights.push_back(w);
            }
        }
        if (g.ctrl.empty() || !parseKnotData(a, 0, 1, g.degree, g.knots)) return false;
    } else if (e->name == "B_SPLINE_CURVE_WITH_KNOTS") {
        a = splitArgs(e->args);
        if (a.size() < 8) return false;
        g.degree = (int)std::strtol(a[1].c_str(), 0, 10);
        std::vector<int> cps;
        if (!parseRefList(a[2], cps)) return false;
        for (size_t i = 0; i < cps.size(); ++i) {
            Vec3 p;
            if (!point3(em, cps[i], p)) return false;
            g.ctrl.push_back(p);
        }
        if (!parseKnotData(a, 6, 7, g.degree, g.knots)) return false;
    } else return false;
    if (g.degree <= 0 || g.ctrl.empty() || (int)g.ctrl.size() != (int)g.knots.size() - g.degree - 1)
        return false;
    if (g.weights.empty()) g.weights.assign(g.ctrl.size(), 1.0);
    if (g.weights.size() != g.ctrl.size()) return false;
    g.kind = 2;
    return true;
}

static Vec3 evalBSpline3D(const CurveGeom3& g, double t) {
    const int n = (int)g.ctrl.size() - 1;
    const int p = g.degree;
    const double lo = g.knots[p], hi = g.knots[n + 1];
    if (hi <= lo) return g.ctrl[0];
    if (t < lo) t = lo;
    if (t > hi) t = hi;
    std::vector<double> b(n + 2, 0.0);
    for (int i = 0; i <= n; ++i)
        b[i] = (t >= g.knots[i] && (t < g.knots[i+1] || (i == n && t <= g.knots[i+1]))) ? 1.0 : 0.0;
    for (int k = 1; k <= p; ++k) {
        for (int i = n; i >= k; --i) {
            double d1 = g.knots[i+k] - g.knots[i];
            double d2 = g.knots[i+k+1] - g.knots[i+1];
            double c1 = d1 > 1e-15 ? (t - g.knots[i]) / d1 : 0.0;
            double c2 = d2 > 1e-15 ? (g.knots[i+k+1] - t) / d2 : 0.0;
            double right = (i + 1 <= n) ? b[i+1] : 0.0;
            b[i] = c1 * b[i] + c2 * right;
        }
    }
    double sw = 0;
    Vec3 acc(0,0,0);
    for (int i = 0; i <= n; ++i) {
        double w = b[i] * g.weights[i];
        sw += w; acc = acc + g.ctrl[i] * (float)w;
    }
    if (std::fabs(sw) < 1e-15) return g.ctrl[0];
    return acc * (float)(1.0 / sw);
}

// 沿曲线自身方向从 p1 采到 p2；不支持的类型退化成直线段。
static void sampleCurve3D(const EntityMap& em, int curveId, const Vec3& p1, const Vec3& p2,
                          std::vector<Vec3>& out) {
    out.clear();
    CurveGeom3 g;
    if (!parseCurveGeom3(em, curveId, g)) { out.push_back(p1); out.push_back(p2); return; }
    if (g.kind == 1) {
        Vec3 d1 = p1 - g.c, d2 = p2 - g.c;
        double a1 = std::atan2(dot(d1, g.yr), dot(d1, g.xr));
        double a2 = std::atan2(dot(d2, g.yr), dot(d2, g.xr));
        double delta = a2 - a1;
        while (delta > M_PI) delta -= TWO_PI;
        while (delta <= -M_PI) delta += TWO_PI;
        // 端点重合 = 整圆（圆柱端面/孔口最常见）
        const bool full = length(p2 - p1) < 1e-4f * std::max(1.0f, (float)g.radius);
        if (full) delta = TWO_PI;
        int n = (int)std::ceil(std::fabs(delta) / TWO_PI * 64.0);
        n = std::max(6, std::min(128, n));
        for (int i = 0; i <= n; ++i) {
            double a = a1 + delta * (double)i / (double)n;
            out.push_back(g.c + (g.xr * (float)std::cos(a) + g.yr * (float)std::sin(a)) * (float)g.radius);
        }
        return;
    }
    if (g.kind == 2) {
        double lo = g.knots[g.degree], hi = g.knots[(int)g.knots.size()-1-g.degree];
        if (!(hi > lo)) { out.push_back(p1); out.push_back(p2); return; }
        for (int i = 0; i <= 24; ++i)
            out.push_back(evalBSpline3D(g, lo + (hi - lo) * (double)i / 24.0));
        // 保证边两端与顶点严格一致（导出器可能带微小端点偏差）
        if (length(out.front() - p2) < length(out.front() - p1)) std::reverse(out.begin(), out.end());
        out.front() = p1; out.back() = p2;
        return;
    }
    out.push_back(p1); out.push_back(p2);
}

// 相邻面各自沿自己的 PCURVE 采样同一条三维边时，点数/位置不同会在渲染时形成细缝。
// 统一按三维弧长重采样：边界顶点由三维曲线决定，两个面必然重合。
static void finalizeSamples(const ParamSurface& surf, std::vector<DVec2>& out) {
    if (out.size() < 2) return;
    std::vector<Vec3> p3;
    p3.reserve(out.size());
    for (size_t i = 0; i < out.size(); ++i) p3.push_back(surfacePoint(surf, out[i]));
    std::vector<double> acc(p3.size(), 0.0);
    for (size_t i = 1; i < p3.size(); ++i)
        acc[i] = acc[i-1] + length(p3[i] - p3[i-1]);
    double total = acc.back();
    if (!(total > 1e-7)) return;
    int seg = (int)std::ceil(total / 0.08);
    seg = std::max(2, std::min(seg, 120));

    std::vector<Vec3> res;
    res.push_back(p3[0]);
    size_t cur = 1;
    for (int i = 1; i < seg; ++i) {
        double target = total * (double)i / (double)seg;
        while (cur < p3.size()-1 && acc[cur] < target) ++cur;
        double span = acc[cur] - acc[cur-1];
        double t = span > 1e-12 ? (target - acc[cur-1]) / span : 0.0;
        res.push_back(p3[cur-1] + (p3[cur] - p3[cur-1]) * (float)t);
    }
    res.push_back(p3.back());

    std::vector<DVec2> q;
    q.reserve(res.size());
    for (size_t i = 0; i < res.size(); ++i) {
        double hint = i ? q.back().x : 0.0;
        DVec2 uv = surfaceInverse(surf, res[i], hint);
        if (q.empty() || std::fabs(q.back().x-uv.x) > UV_EPS || std::fabs(q.back().y-uv.y) > UV_EPS)
            q.push_back(uv);
    }
    out = q;
}

static double angleDelta(double from, double to) {
    double d = to - from;
    while (d >  PI_VALUE) d -= TWO_PI;
    while (d < -PI_VALUE) d += TWO_PI;
    return d;
}

static bool sameUV(const DVec2& a, const DVec2& b) {
    return std::fabs(a.x-b.x) < UV_EPS && std::fabs(a.y-b.y) < UV_EPS;
}

// 圆锥/圆柱面的 u 是角度，参数域以 2π 为周期。同一条边跨过接缝时，
// surfaceInverse 会把相邻点的 u 从 0 附近跳到 2π 附近；耳切把这些点当成
// 相距一整圈，连出横跨整个参数域的假边，三角化结果自交且部分面朝里。
// 按相邻点把 u 展开到连续的分支（差值落在 ±π 内），再三角化。
static void unwrapLoopU(std::vector<DVec2>& p) {
    for (size_t i = 1; i < p.size(); ++i) {
        double delta = angleDelta(p[i-1].x, p[i].x);
        p[i].x = p[i-1].x + delta;
    }
}

static void samplePcurve(const EntityMap& em, const ParamSurface& surf,
                         int pcurveId, int curve3d, const Vec3& p1, const Vec3& p2,
                         std::vector<DVec2>& out) {
    out.clear();
    // PCURVE 本身只是 'surface + DEFINITIONAL_REPRESENTATION'，真正几何在后者里
    for (int depth = 0; depth < 4; ++depth) {
        const StepEntity* pe = getEntity(em, pcurveId);
        if (!pe) break;
        if (pe->name == "PCURVE" || pe->name == "DEFINITIONAL_REPRESENTATION") {
            std::vector<int> repRefs;
            if (pe->name == "PCURVE") {
                std::vector<std::string> pa = splitArgs(pe->args);
                if (pa.size() >= 3) collectRefs(pa[2], repRefs);
            } else {
                collectRefs(pe->args, repRefs);
            }
            if (repRefs.empty()) break;
            pcurveId = repRefs[0];
        } else break;
    }
    CurveGeom g;
    bool haveGeom = parseCurveGeom(em, pcurveId, g);
    // 二维放置的原点/控制点可作为 seam 2π 歧义的参考
    double hintU = 0.0;
    if (haveGeom) {
        if (g.kind == 0) hintU = g.origin.x;
        else if (g.kind == 1) hintU = g.center.x;
        else if (!g.ctrl.empty()) hintU = g.ctrl[0].x;
    }
    DVec2 q1 = surfaceInverse(surf, p1, hintU);
    DVec2 q2 = surfaceInverse(surf, p2, hintU);

    if (haveGeom && g.kind == 2) {
        // B 样条实体的节点区间就是这条边的参数区间，直接整段采样
        if (std::getenv("STEP_DEBUG"))
            std::fprintf(stderr, "STEP_DEBUG bspline id=%d degree=%d ctrl=%d knots=%d\n",
                         pcurveId, g.degree, (int)g.ctrl.size(), (int)g.knots.size());
        double lo = g.knots[g.degree], hi = g.knots[(int)g.knots.size()-1-g.degree];
        int n = 24;
        for (int i = 0; i <= n; ++i) {
            double t = lo + (hi - lo) * (double)i / (double)n;
            DVec2 q = evalBSpline(g, t);
            if (out.empty() || !sameUV(out.back(), q)) out.push_back(q);
        }
        finalizeSamples(surf, out);
        return;
    }
    if (haveGeom && g.kind == 0) {
        double dd = ddot(g.dir, g.dir);
        if (dd < 1e-12) {
            out.push_back(q1); out.push_back(q2); finalizeSamples(surf, out); return;
        }
        // 圆柱面上的整圆边：端点重合，但参数域里是跨越一整圈的直线
        //（例如 u: 0 -> -2π）。此时按方向补出一个周期，否则孔壁只剩一条线。
        const StepEntity* c3 = getEntity(em, curve3d);
        if (std::getenv("STEP_DEBUG"))
            std::fprintf(stderr, "STEP_DEBUG line pcurve=%d curve3d=%d/%s same=%d q1=(%.3f,%.3f) q2=(%.3f,%.3f)\n",
                         pcurveId, curve3d, c3 ? c3->name.c_str() : "null", (int)sameUV(q1,q2),
                         q1.x, q1.y, q2.x, q2.y);
        if (sameUV(q1, q2) && c3 && c3->name == "CIRCLE") {
            int n = 64;
            for (int i = 0; i <= n; ++i) {
                double t = TWO_PI * (double)i / (double)n;
                out.push_back(q1 + g.dir * t);
            }
            finalizeSamples(surf, out);
            return;
        }
        double t1 = ddot(q1 - g.origin, g.dir) / dd;
        double t2 = ddot(q2 - g.origin, g.dir) / dd;
        out.push_back(g.origin + g.dir * t1);
        out.push_back(g.origin + g.dir * t2);
        finalizeSamples(surf, out);
        return;
    }
    if (haveGeom && g.kind == 1 && g.radius > 0) {
        double a1 = std::atan2(q1.y - g.center.y, q1.x - g.center.x);
        double a2 = std::atan2(q2.y - g.center.y, q2.x - g.center.x);
        double delta = angleDelta(a1, a2);
        if (sameUV(q1, q2)) delta = TWO_PI;       // 整圆边
        int n = std::max(6, (int)std::ceil(std::fabs(delta) / TWO_PI * 64));
        n = std::min(n, 128);
        for (int i = 0; i <= n; ++i) {
            double a = a1 + delta * (double)i / (double)n;
            out.push_back(g.center + DVec2(std::cos(a), std::sin(a)) * g.radius);
        }
        if (std::getenv("STEP_DEBUG"))
            std::fprintf(stderr, "STEP_DEBUG circle: q1=(%.3f,%.3f) q2=(%.3f,%.3f) delta=%.3f n=%d first=(%.3f,%.3f)\n",
                         q1.x, q1.y, q2.x, q2.y, delta, n, out[0].x, out[0].y);
        finalizeSamples(surf, out);
        return;
    }
    out.push_back(q1);
    out.push_back(q2);
    finalizeSamples(surf, out);
}

// ---------- 共享边的统一三维采样 ----------

typedef std::map<int, std::vector<Vec3> > CurveCache;
static bool resolvePoint(const EntityMap& em, int vpId, Vec3& out);

// 每个三维边曲线只采样一次：相邻面投影同一个三维点列，不会出现 T 型接缝/黑缝。
static CurveCache buildCurveCache(const EntityMap& em) {
    CurveCache cache;
    for (EntityMap::const_iterator it = em.begin(); it != em.end(); ++it) {
        if (it->second.name != "EDGE_CURVE") continue;
        std::vector<std::string> ea = splitArgs(it->second.args);
        if (ea.size() < 4) continue;
        Vec3 p1, p2;
        if (!resolvePoint(em, parseRef(ea[1]), p1) || !resolvePoint(em, parseRef(ea[2]), p2)) continue;
        int curveId = parseRef(ea[3]);
        const StepEntity* sc = getEntity(em, curveId);
        int curve3d = curveId;
        std::vector<int> refs;
        bool wrapped = false;
        if (sc && (sc->name == "SURFACE_CURVE" || sc->name == "SEAM_CURVE")) {
            collectRefs(sc->args, refs);
            if (refs.empty()) continue;
            curve3d = refs[0];
            wrapped = true;
        } else if (!sc) continue;
        if (cache.count(curve3d)) continue;

        bool got = false;
        for (size_t i = 1; wrapped && i < refs.size() && !got; ++i) {
            const StepEntity* pe = getEntity(em, refs[i]);
            if (!pe || pe->name != "PCURVE") continue;
            std::vector<std::string> pa = splitArgs(pe->args);
            if (pa.size() < 2) continue;
            ParamSurface surf;
            if (!buildSurface(em, parseRef(pa[1]), surf)) continue;
            std::vector<DVec2> uv;
            samplePcurve(em, surf, refs[i], curve3d, p1, p2, uv);
            if (uv.size() < 2) continue;
            std::vector<Vec3> pts;
            for (size_t k = 0; k < uv.size(); ++k) pts.push_back(surfacePoint(surf, uv[k]));
            if (pts.size() >= 2) { cache[curve3d] = pts; got = true; }
        }
        // 没有 PCURVE（SolidWorks 等）：直接采样三维曲线，
        // 由各面各自反投影，边界仍然由同一份三维点列决定，不会出缝。
        if (!got) {
            std::vector<Vec3> pts;
            sampleCurve3D(em, curve3d, p1, p2, pts);
            if (pts.size() >= 2) cache[curve3d] = pts;
        }
    }
    return cache;
}

// ---------- 面环 / 三角化 ----------

static bool resolvePoint(const EntityMap& em, int vpId, Vec3& out) {
    std::vector<std::string> a = argsOf(em, vpId);
    if (a.size() < 2) return false;
    const StepEntity* cp = getEntity(em, parseRef(a[1]));
    if (!cp || cp->name != "CARTESIAN_POINT") return false;
    std::vector<std::string> ca = splitArgs(cp->args);
    return ca.size() >= 2 && parseXYZ(ca[1], out);
}

static int pcurveForSurface(const EntityMap& em, int curveId, int surfaceId,
                            bool reverse, int* out3d) {
    if (out3d) *out3d = -1;
    const StepEntity* sc = getEntity(em, curveId);
    if (!sc || (sc->name != "SURFACE_CURVE" && sc->name != "SEAM_CURVE")) {
        // 直接挂在 EDGE_CURVE 上的三维曲线（SolidWorks 等不写 PCURVE）
        if (out3d && curveId > 0) *out3d = curveId;
        return -1;
    }
    std::vector<int> refs;
    collectRefs(sc->args, refs);
    if (out3d && !refs.empty()) *out3d = refs[0];
    std::vector<int> matches;
    for (size_t i = 1; i < refs.size(); ++i) {
        const StepEntity* p = getEntity(em, refs[i]);
        if (!p || p->name != "PCURVE") continue;
        std::vector<std::string> pa = splitArgs(p->args);
        if (pa.size() >= 2 && parseRef(pa[1]) == surfaceId) matches.push_back(refs[i]);
    }
    if (matches.empty()) return -1;
    // SEAM_CURVE 对同一曲面有两条参数曲线（u=0 与 u=2π）；
    // 环里正向/反向经过缝边时必须分别取，否则圆柱面退化成零宽。
    if (matches.size() >= 2 && reverse) return matches[matches.size()-1];
    return matches[0];
}

static double uvArea(const std::vector<DVec2>& p) {
    double a = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const DVec2& u = p[i];
        const DVec2& v = p[(i+1) % p.size()];
        a += u.x * v.y - v.x * u.y;
    }
    return 0.5 * a;
}

static bool resolveLoopUV(const EntityMap& em, const ParamSurface& surf,
                          int loopId, int surfaceId, const CurveCache& cache,
                          std::vector<DVec2>& out) {
    out.clear();
    const StepEntity* lp = getEntity(em, loopId);
    if (!lp) return false;
    std::vector<std::string> la = splitArgs(lp->args);
    if (la.size() < 2) return false;

    // 旧式 POLY_LOOP：没有 PCURVE，顶点直接落在曲面上，投影到参数域即可。
    if (lp->name == "POLY_LOOP") {
        std::vector<int> evs;
        if (!parseRefList(la[1], evs) || evs.size() < 3) {
            if (std::getenv("STEP_DEBUG"))
                std::fprintf(stderr, "STEP_DEBUG POLY_LOOP %d: evs=%d args=%s\n",
                             loopId, (int)evs.size(), la[1].c_str());
            return false;
        }
        std::vector<Vec3> pts;
        for (size_t i = 0; i < evs.size(); ++i) {
            const StepEntity* ev = getEntity(em, evs[i]);
            if (!ev || ev->name != "EDGE_VERTEX") {
                if (std::getenv("STEP_DEBUG"))
                    std::fprintf(stderr, "STEP_DEBUG POLY_LOOP %d: ev %d 不是 EDGE_VERTEX\n", loopId, evs[i]);
                return false;
            }
            std::vector<std::string> ea = splitArgs(ev->args);
            if (ea.size() < 2) {
                if (std::getenv("STEP_DEBUG"))
                    std::fprintf(stderr, "STEP_DEBUG POLY_LOOP %d: ev %d 参数不足\n", loopId, evs[i]);
                return false;
            }
            Vec3 p;
            if (!resolvePoint(em, parseRef(ea[1]), p)) {
                if (std::getenv("STEP_DEBUG"))
                    std::fprintf(stderr, "STEP_DEBUG POLY_LOOP %d: 点 %d 解析失败\n", loopId, parseRef(ea[1]));
                return false;
            }
            pts.push_back(p);
        }
        for (size_t i = 0; i < pts.size(); ++i) {
            DVec2 uv = surfaceInverse(surf, pts[i], 0.0);
            if (out.empty() || !sameUV(out.back(), uv)) out.push_back(uv);
        }
        // 某些简化夹具的 PLANE 法线与实际顶点平面不一致；按顶点重新拟合平面。
        if (out.size() < 3 && pts.size() >= 3) {
            ParamSurface fitted;
            fitted.kind = 0;
            fitted.o = pts[0];
            fitted.x = normalize(pts[1] - pts[0]);
            fitted.n = normalize(cross(pts[1] - pts[0], pts[2] - pts[0]));
            fitted.y = normalize(cross(fitted.n, fitted.x));
            out.clear();
            for (size_t i = 0; i < pts.size(); ++i) {
                DVec2 uv = surfaceInverse(fitted, pts[i], 0.0);
                if (out.empty() || !sameUV(out.back(), uv)) out.push_back(uv);
            }
        }
        if (out.size() >= 2 && sameUV(out.front(), out.back())) out.pop_back();
        if (std::getenv("STEP_DEBUG"))
            std::fprintf(stderr, "STEP_DEBUG POLY_LOOP %d: 得到 %d 个二维点\n", loopId, (int)out.size());
        return out.size() >= 3;
    }
    if (lp->name != "EDGE_LOOP") return false;
    std::vector<int> edges;
    if (!parseRefList(la[1], edges) || edges.empty()) return false;

    for (size_t i = 0; i < edges.size(); ++i) {
        const StepEntity* oe = getEntity(em, edges[i]);
        if (!oe || oe->name != "ORIENTED_EDGE") {
            if (std::getenv("STEP_DEBUG")) std::fprintf(stderr, "STEP_DEBUG loop %d: edge %d 非 ORIENTED_EDGE\n", loopId, edges[i]);
            return false;
        }
        std::vector<std::string> oa = splitArgs(oe->args);
        if (oa.size() < 5) {
            if (std::getenv("STEP_DEBUG")) std::fprintf(stderr, "STEP_DEBUG loop %d: ORIENTED_EDGE 参数 %d\n", loopId, (int)oa.size());
            return false;
        }
        int edgeId = parseRef(oa[3]);
        bool reverse = ext::lower(oa[4]).find('f') != std::string::npos;
        const StepEntity* ec = getEntity(em, edgeId);
        if (!ec || ec->name != "EDGE_CURVE") {
            if (std::getenv("STEP_DEBUG")) std::fprintf(stderr, "STEP_DEBUG loop %d: edge %d 非 EDGE_CURVE\n", loopId, edgeId);
            return false;
        }
        std::vector<std::string> ea = splitArgs(ec->args);
        if (ea.size() < 4) {
            if (std::getenv("STEP_DEBUG")) std::fprintf(stderr, "STEP_DEBUG loop %d: EDGE_CURVE 参数 %d\n", loopId, (int)ea.size());
            return false;
        }
        Vec3 p1, p2;
        if (!resolvePoint(em, parseRef(ea[1]), p1) || !resolvePoint(em, parseRef(ea[2]), p2)) {
            if (std::getenv("STEP_DEBUG")) std::fprintf(stderr, "STEP_DEBUG loop %d: 端点解析失败\n", loopId);
            return false;
        }
        int curveId = parseRef(ea[3]);
        int curve3d = -1;
        int pcurveId = pcurveForSurface(em, curveId, surfaceId, reverse, &curve3d);
        CurveCache::const_iterator ci = cache.find(curve3d);
        if (ci != cache.end() && ci->second.size() >= 2) {
            // 用共享的三维点列投影到本面的参数域，保证相邻面边界完全重合
            std::vector<Vec3> shared = ci->second;
            if (reverse) std::reverse(shared.begin(), shared.end());
            // 缝边在参数域里是 u=常数 的直线；反投影会把它折回同一侧，
            // 导致圆柱面退化成零宽，因此直接用 PCURVE 给出的 u 值。
            CurveGeom seam;
            bool fixedU = false;
            double fixedBase = 0.0;
            if (pcurveId >= 0) {
                int gid = pcurveId;
                for (int d = 0; d < 4; ++d) {
                    const StepEntity* pe = getEntity(em, gid);
                    if (!pe || (pe->name != "PCURVE" && pe->name != "DEFINITIONAL_REPRESENTATION")) break;
                    std::vector<int> rr;
                    if (pe->name == "PCURVE") {
                        std::vector<std::string> pa = splitArgs(pe->args);
                        if (pa.size() >= 3) collectRefs(pa[2], rr);
                    } else collectRefs(pe->args, rr);
                    if (rr.empty()) break;
                    gid = rr[0];
                }
                if (parseCurveGeom(em, gid, seam) && seam.kind == 0 && std::fabs(seam.dir.x) < 0.1) {
                    fixedU = true;
                    fixedBase = seam.origin.x;
                }
            }
            for (size_t k = 0; k < shared.size(); ++k) {
                double hint = out.empty() ? 0.0 : out.back().x;
                DVec2 uv = surfaceInverse(surf, shared[k], hint);
                if (fixedU) {
                    double shift = std::floor((hint - fixedBase) / TWO_PI + 0.5);
                    uv.x = fixedBase + shift * TWO_PI;
                }
                if (out.empty() || std::fabs(out.back().x-uv.x) > UV_EPS ||
                    std::fabs(out.back().y-uv.y) > UV_EPS) out.push_back(uv);
            }
            continue;
        }
        if (pcurveId < 0) {
            if (std::getenv("STEP_DEBUG"))
                std::fprintf(stderr, "STEP_DEBUG loop %d: 找不到曲面 %d 的 PCURVE (edge %d)\n",
                             loopId, surfaceId, edgeId);
            return false;
        }
        std::vector<DVec2> seg;
        // 采样始终按 EDGE_CURVE 自身方向；ORIENTED_EDGE 的 .F. 由下面的反转处理。
        samplePcurve(em, surf, pcurveId, curve3d, p1, p2, seg);
        if (seg.empty()) {
            if (std::getenv("STEP_DEBUG"))
                std::fprintf(stderr, "STEP_DEBUG loop %d: PCURVE %d 采样为空 (edge %d)\n",
                             loopId, pcurveId, edgeId);
            return false;
        }
        if (reverse) std::reverse(seg.begin(), seg.end());
        for (size_t k = 0; k < seg.size(); ++k)
            if (out.empty() || !sameUV(out.back(), seg[k])) out.push_back(seg[k]);
    }
    // 先展开接缝两侧的 u，否则闭合点实际相差 2π，sameUV 检测不到。
    // 只有圆柱/圆锥/球/环面的 u 是角度；B 样条的 u 是节点参数，不能按 2π 折。
    const bool angularU = surf.kind >= 1 && surf.kind <= 4;
    if (angularU && out.size() >= 3) {
        unwrapLoopU(out);
        if (sameUV(out.front(), out.back())) out.pop_back();
    }
    if (out.size() >= 2 && sameUV(out.front(), out.back())) out.pop_back();
    // 整圆 + 缝边组成的环在参数域具有 2π 周期性；若两侧被折到同一 u，
    // 面积会退化成 0。尝试在某个顶点后整段平移 ±2π，恢复真实矩形域。
    if (angularU && out.size() > 4 && std::fabs(uvArea(out)) < 1e-6) {
        double best = std::fabs(uvArea(out));
        int bestAt = -1, bestSign = 0;
        for (int s = 1; s < (int)out.size(); ++s) {
            for (int sg = -1; sg <= 1; sg += 2) {
                std::vector<DVec2> test = out;
                for (int i = s; i < (int)test.size(); ++i) test[i].x += sg * TWO_PI;
                double a = std::fabs(uvArea(test));
                if (a > best + 1e-9) { best = a; bestAt = s; bestSign = sg; }
            }
        }
        if (bestAt > 0)
            for (int i = bestAt; i < (int)out.size(); ++i) out[i].x += bestSign * TWO_PI;
    }

    if (std::getenv("STEP_DEBUG")) {
        std::fprintf(stderr, "STEP_DEBUG loop %d: EDGE_LOOP 得到 %d 点", loopId, (int)out.size());
        if (!out.empty()) {
            double minx=out[0].x,maxx=out[0].x,miny=out[0].y,maxy=out[0].y;
            for (size_t i=1;i<out.size();++i) {
                minx=std::min(minx,out[i].x); maxx=std::max(maxx,out[i].x);
                miny=std::min(miny,out[i].y); maxy=std::max(maxy,out[i].y);
            }
            std::fprintf(stderr, " first=(%.3f,%.3f) last=(%.3f,%.3f) u=[%.3f,%.3f] v=[%.3f,%.3f]",
                         out[0].x, out[0].y, out.back().x, out.back().y, minx,maxx,miny,maxy);
        }
        std::fprintf(stderr, "\n");
    }
    return out.size() >= 3;
}

// 旧式 POLY_LOOP 且 PLANE 法线与顶点不一致时的兜底：直接在三维三角化。
static bool resolveLoopXYZ(const EntityMap& em, int loopId, std::vector<Vec3>& out) {
    out.clear();
    const StepEntity* lp = getEntity(em, loopId);
    if (!lp || lp->name != "POLY_LOOP") return false;
    std::vector<std::string> la = splitArgs(lp->args);
    std::vector<int> evs;
    if (la.size() < 2 || !parseRefList(la[1], evs) || evs.size() < 3) return false;
    for (size_t i = 0; i < evs.size(); ++i) {
        const StepEntity* ev = getEntity(em, evs[i]);
        if (!ev || ev->name != "EDGE_VERTEX") return false;
        std::vector<std::string> ea = splitArgs(ev->args);
        Vec3 p;
        if (ea.size() < 2 || !resolvePoint(em, parseRef(ea[1]), p)) return false;
        if (out.empty() || length(p - out.back()) > 1e-5f) out.push_back(p);
    }
    if (out.size() >= 2 && length(out.front() - out.back()) < 1e-5f) out.pop_back();
    return out.size() >= 3;
}

static double signedArea(const std::vector<DVec2>& p) {
    double a = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const DVec2& u = p[i];
        const DVec2& v = p[(i+1) % p.size()];
        a += u.x * v.y - v.x * u.y;
    }
    return 0.5 * a;
}

static std::vector<DVec2> bridgeHoles(std::vector<DVec2> outer,
                                      const std::vector<std::vector<DVec2> >& holes) {
    std::vector<DVec2> cur = outer;
    for (size_t h = 0; h < holes.size(); ++h) {
        const std::vector<DVec2>& hole = holes[h];
        if (hole.size() < 3 || cur.size() < 3) continue;
        size_t oi = 0, hi = 0;
        double best = 1e300;
        for (size_t i = 0; i < cur.size(); ++i)
            for (size_t j = 0; j < hole.size(); ++j) {
                DVec2 d = cur[i] - hole[j];
                double dist = ddot(d, d);
                if (dist < best) { best = dist; oi = i; hi = j; }
            }
        // 无重复点桥接：从 O(i+1) 绕外环一周到 O(i)，再沿孔环回到起点。
        // 两条桥 O(i)->H(j) 与 H(j-1)->O(i+1) 分开，耳切不会跨孔连边。
        std::vector<DVec2> next;
        const size_t n = cur.size();
        for (size_t k = 1; k <= n; ++k) next.push_back(cur[(oi + k) % n]);
        for (size_t k = 0; k < hole.size(); ++k) next.push_back(hole[(hi + k) % hole.size()]);
        cur = next;
    }
    return cur;
}

// ---------- 三维兜底三角化（B 样条面反投影失败时） ----------
//
// 有些 B 样条面在参数域是「秩 1」的窄带（两条轨线只差 0.5mm 且方向与走向平行），
// 点反投影有无穷多解、牛顿必然病态。这类面的边界三维采样点本身就在曲面上，
// 直接在最佳拟合平面里耳切即可：顶点位置准确，牺牲的只是面内鼓包的细分。

// 收集 EDGE_LOOP 的三维边界，用与 resolveLoopUV 同一份三维缓存，保证与相邻面重合。
static bool resolveLoopXYZEdges(const EntityMap& em, int loopId, const CurveCache& cache,
                                std::vector<Vec3>& out) {
    out.clear();
    const StepEntity* lp = getEntity(em, loopId);
    if (!lp) return false;
    if (lp->name == "POLY_LOOP") return resolveLoopXYZ(em, loopId, out);
    if (lp->name != "EDGE_LOOP") return false;
    std::vector<std::string> la = splitArgs(lp->args);
    if (la.size() < 2) return false;
    std::vector<int> edges;
    if (!parseRefList(la[1], edges)) return false;
    for (size_t i = 0; i < edges.size(); ++i) {
        const StepEntity* oe = getEntity(em, edges[i]);
        if (!oe || oe->name != "ORIENTED_EDGE") return false;
        std::vector<std::string> oa = splitArgs(oe->args);
        if (oa.size() < 5) return false;
        const bool reverse = ext::lower(oa[4]).find('f') != std::string::npos;
        const StepEntity* ec = getEntity(em, parseRef(oa[3]));
        if (!ec || ec->name != "EDGE_CURVE") return false;
        std::vector<std::string> ea = splitArgs(ec->args);
        if (ea.size() < 4) return false;
        int curve3d = parseRef(ea[3]);
        const StepEntity* sc = getEntity(em, curve3d);
        if (sc && (sc->name == "SURFACE_CURVE" || sc->name == "SEAM_CURVE")) {
            std::vector<int> refs;
            collectRefs(sc->args, refs);
            if (!refs.empty()) curve3d = refs[0];
        }
        CurveCache::const_iterator ci = cache.find(curve3d);
        if (ci == cache.end() || ci->second.size() < 2) return false;
        std::vector<Vec3> pts = ci->second;
        if (reverse) std::reverse(pts.begin(), pts.end());
        for (size_t k = 0; k < pts.size(); ++k)
            if (out.empty() || length(pts[k] - out.back()) > 1e-6f) out.push_back(pts[k]);
    }
    if (out.size() >= 2 && length(out.front() - out.back()) < 1e-5f) out.pop_back();
    return out.size() >= 3;
}

// 索引版孔桥接：只在最近的一对顶点之间开路，保证耳切不会跨孔连边
static std::vector<int> bridgeHolesIdx(const std::vector<int>& outer,
                                       const std::vector<std::vector<int> >& holes,
                                       const std::vector<DVec2>& p2) {
    std::vector<int> cur = outer;
    for (size_t h = 0; h < holes.size(); ++h) {
        const std::vector<int>& hole = holes[h];
        if (hole.size() < 3 || cur.size() < 3) continue;
        size_t oi = 0, hi = 0;
        double best = 1e300;
        for (size_t i = 0; i < cur.size(); ++i)
            for (size_t j = 0; j < hole.size(); ++j) {
                const DVec2 d = p2[cur[i]] - p2[hole[j]];
                const double dist = ddot(d, d);
                if (dist < best) { best = dist; oi = i; hi = j; }
            }
        std::vector<int> next;
        const size_t n = cur.size();
        for (size_t k = 1; k <= n; ++k) next.push_back(cur[(oi + k) % n]);
        for (size_t k = 0; k < hole.size(); ++k) next.push_back(hole[(hi + k) % hole.size()]);
        cur = next;
    }
    return cur;
}

static int emitFaceTriangles3D(const std::vector<std::vector<Vec3> >& loops,
                               const Mat4& faceXf, bool flip, bool hasColor, const Vec3& col,
                               Mesh& mesh, std::vector<Vec3>& colors, bool& usedColor) {
    if (loops.empty()) return 0;
    // 外环 = 三维面积最大的环；法线用 Newell 公式（对非平面多边形也稳定）
    size_t outer = 0;
    double bestArea = 0;
    Vec3 bestN(0,0,0);
    for (size_t l = 0; l < loops.size(); ++l) {
        if (loops[l].size() < 3) continue;
        Vec3 n(0,0,0);
        for (size_t i = 0; i < loops[l].size(); ++i) {
            const Vec3& a = loops[l][i];
            const Vec3& b = loops[l][(i + 1) % loops[l].size()];
            n = n + cross(a, b);
        }
        const double area = length(n) * 0.5;
        if (area > bestArea) { bestArea = area; outer = l; bestN = n; }
    }
    if (bestArea < 1e-9) return 0;
    const Vec3 nrm = normalize(bestN);
    Vec3 ref = loops[outer][1] - loops[outer][0];
    ref = ref - nrm * dot(ref, nrm);
    if (length(ref) < 1e-9) return 0;
    const Vec3 bx = normalize(ref), by = cross(nrm, bx);

    std::vector<Vec3> all3;
    std::vector<DVec2> p2;
    std::vector<std::vector<int> > idx(loops.size());
    for (size_t l = 0; l < loops.size(); ++l) {
        for (size_t i = 0; i < loops[l].size(); ++i) {
            const Vec3& p = loops[l][i];
            idx[l].push_back((int)all3.size());
            all3.push_back(p);
            p2.push_back(DVec2((double)dot(p, bx), (double)dot(p, by)));
        }
    }
    std::vector<int> outerIdx = idx[outer];
    // 外环统一成 CCW
    {
        double a = 0;
        for (size_t i = 0; i < outerIdx.size(); ++i) {
            const DVec2& u = p2[outerIdx[i]];
            const DVec2& v = p2[outerIdx[(i + 1) % outerIdx.size()]];
            a += u.x * v.y - v.x * u.y;
        }
        if (a < 0) std::reverse(outerIdx.begin(), outerIdx.end());
    }
    std::vector<std::vector<int> > holes;
    for (size_t l = 0; l < loops.size(); ++l) {
        if (l == outer) continue;
        std::vector<int> h = idx[l];
        double a = 0;
        for (size_t i = 0; i < h.size(); ++i) {
            const DVec2& u = p2[h[i]];
            const DVec2& v = p2[h[(i + 1) % h.size()]];
            a += u.x * v.y - v.x * u.y;
        }
        if (a > 0) std::reverse(h.begin(), h.end());
        holes.push_back(h);
    }
    std::vector<int> poly = bridgeHolesIdx(outerIdx, holes, p2);
    if (poly.size() < 3) return 0;

    std::vector<Vec3> flat(poly.size());
    for (size_t i = 0; i < poly.size(); ++i)
        flat[i] = Vec3((float)p2[poly[i]].x, (float)p2[poly[i]].y, 0.0f);
    std::vector<int> tri;
    ext::triangulatePolygon(flat, tri);
    if (tri.size() < 3) return 0;

    int added = 0;
    for (size_t t = 0; t + 2 < tri.size(); t += 3) {
        int i0 = tri[t], i1 = tri[t+1], i2 = tri[t+2];
        if (i0 < 0 || i1 < 0 || i2 < 0 ||
            (size_t)i0 >= poly.size() || (size_t)i1 >= poly.size() || (size_t)i2 >= poly.size())
            continue;
        double area2 = (flat[i1].x-flat[i0].x)*(flat[i2].y-flat[i0].y)
                     - (flat[i1].y-flat[i0].y)*(flat[i2].x-flat[i0].x);
        if (std::fabs(area2) < 1e-14) continue;
        if (area2 < 0) std::swap(i1, i2);
        if (flip) std::swap(i1, i2);
        const Vec3 p0 = xformPoint(faceXf, all3[poly[i0]]);
        const Vec3 p1 = xformPoint(faceXf, all3[poly[i1]]);
        const Vec3 p2 = xformPoint(faceXf, all3[poly[i2]]);
        if (degenerate3(p0, p1, p2)) continue;
        if (mesh.pos.size() > 0xFFFFFFFFull - 3) break;
        uint32_t base = (uint32_t)mesh.pos.size();
        mesh.pos.push_back(p0); mesh.pos.push_back(p1); mesh.pos.push_back(p2);
        mesh.idx.push_back(base); mesh.idx.push_back(base+1); mesh.idx.push_back(base+2);
        colors.push_back(col); colors.push_back(col); colors.push_back(col);
        if (hasColor) usedColor = true;
        ++added;
    }
    return added;
}

static bool namedColor(const std::string& n, Vec3& c) {
    if (n == "red") c = Vec3(1, 0, 0);
    else if (n == "green") c = Vec3(0, 1, 0);
    else if (n == "blue") c = Vec3(0, 0, 1);
    else if (n == "yellow") c = Vec3(1, 1, 0);
    else if (n == "magenta") c = Vec3(1, 0, 1);
    else if (n == "cyan") c = Vec3(0, 1, 1);
    else if (n == "black") c = Vec3(0, 0, 0);
    else if (n == "white") c = Vec3(1, 1, 1);
    else return false;
    return true;
}

static std::string unquote(const std::string& s) {
    std::string t = ext::trim(s);
    if (t.size() >= 2 && t[0] == '\'' && t[t.size()-1] == '\'') t = t.substr(1, t.size()-2);
    std::string r;
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] == '\'' && i+1 < t.size() && t[i+1] == '\'') { r.push_back('\''); ++i; }
        else r.push_back(t[i]);
    }
    return r;
}

static bool findColorInGraph(const EntityMap& em, int id, Vec3& color,
                             std::set<int>& visited, int depth) {
    if (depth > 16 || id < 0 || !visited.insert(id).second) return false;
    const StepEntity* e = getEntity(em, id);
    if (!e) return false;
    if (e->name == "COLOUR_RGB") {
        std::vector<std::string> a = splitArgs(e->args);
        if (a.size() >= 4) {
            double rgb[3];
            bool ok = true;
            for (int k = 0; k < 3; ++k) {
                bool good = false;
                rgb[k] = parseDouble(a[k+1], good);
                if (!good) { ok = false; break; }
                if (rgb[k] > 1.0) rgb[k] /= 255.0;
                rgb[k] = std::max(0.0, std::min(1.0, rgb[k]));
            }
            if (ok) { color = Vec3((float)rgb[0], (float)rgb[1], (float)rgb[2]); return true; }
        }
    } else if (e->name == "DRAUGHTING_PRE_DEFINED_COLOUR") {
        std::vector<std::string> a = splitArgs(e->args);
        if (!a.empty() && namedColor(ext::lower(unquote(a[0])), color)) return true;
    }
    std::vector<int> refs;
    collectRefs(e->args, refs);
    for (size_t i = 0; i < refs.size(); ++i)
        if (findColorInGraph(em, refs[i], color, visited, depth+1)) return true;
    return false;
}

static std::map<int, Vec3> buildFaceColors(const EntityMap& em) {
    std::map<int, Vec3> r;
    for (EntityMap::const_iterator it = em.begin(); it != em.end(); ++it) {
        if (it->second.name != "STYLED_ITEM") continue;
        std::vector<std::string> a = splitArgs(it->second.args);
        if (a.size() < 3) continue;
        int target = parseRef(a[2]);
        const StepEntity* te = getEntity(em, target);
        if (!te || te->name != "ADVANCED_FACE") continue;
        std::vector<int> starts;
        collectRefs(a[1], starts);
        for (size_t i = 0; i < starts.size(); ++i) {
            std::set<int> visited;
            Vec3 c;
            if (findColorInGraph(em, starts[i], c, visited, 0)) { r[target] = c; break; }
        }
    }
    return r;
}

// ---------------- 装配：representation 层级 + ITEM_DEFINED_TRANSFORMATION ----------------
//
// 方向约定与 OCCT STEPControl_ActorRead 一致：
//   ItemDefinedTransformation(item1, item2) 里 item1 位于父/装配坐标系、item2 位于子/零件
//   坐标系，子→父的刚体变换是 P1 * P2^-1；默认 rep_1 是子件、rep_2 是父件。
//   若 NAUO 显示 rep_1 其实是父件（OCCT 的 SRRReversed），则取上式的逆。
//   父/子不靠参数顺序猜：优先 CDSR → PRODUCT_DEFINITION_SHAPE → NAUO 判定，
//   缺失时才退回默认顺序，并计入 inferred 由上层提示，避免「看起来对其实错了」。

static Vec3 xformPoint(const Mat4& m, const Vec3& p) {
    return Vec3(m.m[0]*p.x + m.m[4]*p.y + m.m[8]*p.z  + m.m[12],
                m.m[1]*p.x + m.m[5]*p.y + m.m[9]*p.z  + m.m[13],
                m.m[2]*p.x + m.m[6]*p.y + m.m[10]*p.z + m.m[14]);
}

// 刚体变换求逆：R^T，平移取 -R^T * t（不做法向/尺度修正，装配只有刚体）。
static Mat4 rigidInverse(const Mat4& t) {
    Mat4 r;
    r.m[0]=t.m[0]; r.m[1]=t.m[4]; r.m[2]=t.m[8];
    r.m[4]=t.m[1]; r.m[5]=t.m[5]; r.m[6]=t.m[9];
    r.m[8]=t.m[2]; r.m[9]=t.m[6]; r.m[10]=t.m[10];
    const Vec3 tr(t.m[12], t.m[13], t.m[14]);
    r.m[12] = -(r.m[0]*tr.x + r.m[4]*tr.y + r.m[8]*tr.z);
    r.m[13] = -(r.m[1]*tr.x + r.m[5]*tr.y + r.m[9]*tr.z);
    r.m[14] = -(r.m[2]*tr.x + r.m[6]*tr.y + r.m[10]*tr.z);
    r.m[3]=r.m[7]=r.m[11]=0.0f; r.m[15]=1.0f;
    return r;
}

static bool axis2PlacementMat(const EntityMap& em, int id, Mat4& out) {
    const StepEntity* e = getEntity(em, id);
    if (!e) return false;
    std::vector<std::string> a = splitArgs(e->args);
    if (a.size() < 2 || parseRef(a[1]) <= 0) return false;
    Vec3 o;
    if (!point3(em, parseRef(a[1]), o)) return false;
    Vec3 z(0,0,1), x(1,0,0);
    if (a.size() >= 3 && parseRef(a[2]) > 0) direction3(em, parseRef(a[2]), z);
    if (a.size() >= 4 && parseRef(a[3]) > 0) direction3(em, parseRef(a[3]), x);
    z = normalize(z);
    x = x - z * dot(x, z);
    if (length(x) < 1e-6f) {                     // ref_direction 与 axis 平行时另取正交轴
        const Vec3 t = (std::fabs(z.x) < 0.9f) ? Vec3(1,0,0) : Vec3(0,1,0);
        x = normalize(cross(t, z));
    } else {
        x = normalize(x);
    }
    const Vec3 y = cross(z, x);
    out.identity();
    out.m[0]=x.x; out.m[1]=x.y; out.m[2]=x.z;
    out.m[4]=y.x; out.m[5]=y.y; out.m[6]=y.z;
    out.m[8]=z.x; out.m[9]=z.y; out.m[10]=z.z;
    out.m[12]=o.x; out.m[13]=o.y; out.m[14]=o.z;
    return true;
}

// ITEM_DEFINED_TRANSFORMATION 或复杂实例里的同名子实体；返回子→父变换。
// 其它算子（CARTESIAN_TRANSFORMATION_OPERATOR_3D 等）不猜，交给调用方记为 unresolved。
static bool itemTransformMat(const EntityMap& em, int xfId, Mat4& out) {
    const StepEntity* e = getEntity(em, xfId);
    if (!e) return false;
    std::string args = e->args;
    if (e->name == "__COMPLEX__") {
        if (!subEntityArgs(e->args, "ITEM_DEFINED_TRANSFORMATION", args)) return false;
    } else if (e->name != "ITEM_DEFINED_TRANSFORMATION") {
        return false;
    }
    std::vector<std::string> a = splitArgs(args);
    if (a.size() < 4) return false;
    Mat4 p1, p2;
    if (!axis2PlacementMat(em, parseRef(a[2]), p1)) return false;
    if (!axis2PlacementMat(em, parseRef(a[3]), p2)) return false;
    out = p1 * rigidInverse(p2);                 // item1=父, item2=子
    return true;
}

// 解析 REPRESENTATION_RELATIONSHIP(_WITH_TRANSFORMATION)，简单实例与复杂实例都覆盖。
static bool repRelationship(const StepEntity& e, int& rep1, int& rep2, int& xfId, bool& hasXf) {
    std::string rr, rrt;
    if (e.name == "REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION") {
        std::vector<std::string> a = splitArgs(e.args);
        if (a.size() < 5) return false;
        rep1 = parseRef(a[2]); rep2 = parseRef(a[3]); xfId = parseRef(a[4]); hasXf = true;
        return true;
    }
    // 简单实体形式（SolidWorks 用它把 SHAPE_REPRESENTATION 与
    // ADVANCED_BREP_SHAPE_REPRESENTATION 关联起来，没有变换）
    if (e.name == "REPRESENTATION_RELATIONSHIP" || e.name == "SHAPE_REPRESENTATION_RELATIONSHIP") {
        std::vector<std::string> a = splitArgs(e.args);
        if (a.size() < 4) return false;
        rep1 = parseRef(a[2]); rep2 = parseRef(a[3]);
        hasXf = false; xfId = 0;
        return rep1 > 0 && rep2 > 0;
    }
    if (e.name != "__COMPLEX__") return false;
    if (!subEntityArgs(e.args, "REPRESENTATION_RELATIONSHIP", rr)) return false;
    std::vector<std::string> a = splitArgs(rr);
    if (a.size() < 4) return false;
    rep1 = parseRef(a[2]); rep2 = parseRef(a[3]);
    hasXf = subEntityArgs(e.args, "REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION", rrt);
    xfId = 0;
    if (hasXf) {
        std::vector<std::string> b = splitArgs(rrt);
        if (!b.empty()) xfId = parseRef(b[0]);
    }
    return true;
}

static void collectShellFaces(const EntityMap& em, int shellId, std::vector<int>& faces) {
    const StepEntity* sh = getEntity(em, shellId);
    if (!sh || (sh->name != "CLOSED_SHELL" && sh->name != "OPEN_SHELL")) return;
    std::vector<std::string> a = splitArgs(sh->args);
    if (a.size() < 2) return;
    collectRefs(a[1], faces);
}

static void collectRepFaces(const EntityMap& em, int repId, std::vector<int>& faces) {
    const StepEntity* r = getEntity(em, repId);
    if (!r) return;
    std::vector<std::string> a = splitArgs(r->args);
    if (a.size() < 2) return;
    std::vector<int> items;
    collectRefs(a[1], items);
    for (size_t i = 0; i < items.size(); ++i) {
        const StepEntity* it = getEntity(em, items[i]);
        if (!it) continue;
        if (it->name == "ADVANCED_FACE") { faces.push_back(items[i]); continue; }
        if (it->name == "MANIFOLD_SOLID_BREP" || it->name == "FACETED_BREP") {
            std::vector<std::string> sa = splitArgs(it->args);
            if (sa.size() >= 2) collectShellFaces(em, parseRef(sa[1]), faces);
        } else if (it->name == "BREP_WITH_VOIDS") {
            std::vector<std::string> sa = splitArgs(it->args);
            if (sa.size() >= 2) collectShellFaces(em, parseRef(sa[1]), faces);
            if (sa.size() >= 3) {
                std::vector<int> voids;
                collectRefs(sa[2], voids);
                for (size_t k = 0; k < voids.size(); ++k) collectShellFaces(em, voids[k], faces);
            }
        }
    }
}

struct StepRepEdge { int parent; int child; Mat4 m; };

struct StepAssemblyInfo {
    std::map<int, std::vector<Mat4> > faceXform;  // faceId -> 各实例的 子→根 累计变换
    int applied;                     // 成功应用的装配关系数（含实例）
    int inferred;                    // 缺少 NAUO、按默认 rep 顺序推断的关系数
    int unresolved;                  // 关系存在但算子/placement 无法解析
    int sharedFaces;                 // 同一面被多个 rep 引用（实例化未展开）
    int mappedItems;                 // MAPPED_ITEM 数量
    int instances;                   // 展开出的实例总数
    StepAssemblyInfo() : applied(0), inferred(0), unresolved(0), sharedFaces(0),
                         mappedItems(0), instances(0) {}
};

static StepAssemblyInfo resolveAssembly(const EntityMap& em) {
    StepAssemblyInfo as;

    // 1) rep -> faces
    std::map<int, std::vector<int> > repFaces;
    for (EntityMap::const_iterator it = em.begin(); it != em.end(); ++it) {
        const std::string& n = it->second.name;
        if (n != "ADVANCED_BREP_SHAPE_REPRESENTATION" &&
            n != "MANIFOLD_SURFACE_SHAPE_REPRESENTATION" &&
            n != "FACETED_BREP_SHAPE_REPRESENTATION" &&
            n != "SHAPE_REPRESENTATION") continue;
        std::vector<int> faces;
        collectRepFaces(em, it->first, faces);
        if (!faces.empty()) repFaces[it->first] = faces;
    }
    // 单独记 face -> rep（同一面出现在多个 rep 说明有实例化，当前只能取第一个）
    std::map<int, int> faceRep;
    for (std::map<int, std::vector<int> >::const_iterator rf = repFaces.begin(); rf != repFaces.end(); ++rf) {
        for (size_t i = 0; i < rf->second.size(); ++i) {
            std::map<int, int>::iterator p = faceRep.find(rf->second[i]);
            if (p == faceRep.end()) faceRep[rf->second[i]] = rf->first;
            else if (p->second != rf->first) ++as.sharedFaces;
        }
    }
    if (std::getenv("STEP_DEBUG"))
        std::fprintf(stderr, "STEP_DEBUG repFaces: %d 个 rep 带面，共 %d 个面引用，faceRep=%d\n",
                     (int)repFaces.size(), (int)faceRep.size(), (int)faceRep.size());

    // 2) rep -> product_definition：SHAPE_DEFINITION_REPRESENTATION(pds, rep)
    std::map<int, int> pdsToDef, repToDef;
    for (EntityMap::const_iterator it = em.begin(); it != em.end(); ++it) {
        if (it->second.name != "PRODUCT_DEFINITION_SHAPE") continue;
        std::vector<std::string> a = splitArgs(it->second.args);
        if (a.size() >= 3 && parseRef(a[2]) > 0) pdsToDef[it->first] = parseRef(a[2]);
    }
    for (EntityMap::const_iterator it = em.begin(); it != em.end(); ++it) {
        if (it->second.name != "SHAPE_DEFINITION_REPRESENTATION") continue;
        std::vector<std::string> a = splitArgs(it->second.args);
        if (a.size() < 2) continue;
        const int pds = parseRef(a[0]), rep = parseRef(a[1]);
        std::map<int, int>::const_iterator pd = pdsToDef.find(pds);
        if (pd != pdsToDef.end() && rep > 0) repToDef[rep] = pd->second;
    }

    // 3) CDSR -> (父 PD, 子 PD)：CONTEXT_DEPENDENT_SHAPE_REPRESENTATION(rr, pds)
    //    pds -> PRODUCT_DEFINITION_SHAPE -> NEXT_ASSEMBLY_USAGE_OCCURRENCE
    //    NAUO 属性顺序：id, name, description, relating(父), related(子), reference_designator
    std::map<int, std::pair<int, int> > rrToPds;
    for (EntityMap::const_iterator it = em.begin(); it != em.end(); ++it) {
        if (it->second.name != "CONTEXT_DEPENDENT_SHAPE_REPRESENTATION") continue;
        std::vector<std::string> a = splitArgs(it->second.args);
        if (a.size() < 2) continue;
        const int rr = parseRef(a[0]), pds = parseRef(a[1]);
        std::map<int, int>::const_iterator pd = pdsToDef.find(pds);
        if (pd == pdsToDef.end()) continue;
        const StepEntity* nauo = getEntity(em, pd->second);
        if (!nauo || nauo->name != "NEXT_ASSEMBLY_USAGE_OCCURRENCE") continue;
        std::vector<std::string> na = splitArgs(nauo->args);
        if (na.size() < 5) continue;
        const int parentPd = parseRef(na[3]), childPd = parseRef(na[4]);
        if (parentPd > 0 && childPd > 0) rrToPds[rr] = std::make_pair(parentPd, childPd);
    }

    // 4) 关系 -> 边
    std::vector<StepRepEdge> edges;
    for (EntityMap::const_iterator it = em.begin(); it != em.end(); ++it) {
        if (it->second.name == "MAPPED_ITEM") { ++as.mappedItems; continue; }
        int r1 = 0, r2 = 0, xf = 0;
        bool hasXf = false;
        if (!repRelationship(it->second, r1, r2, xf, hasXf)) continue;
        if (!hasXf) continue;                     // 同零件 shape rep ↔ brep rep 的无变换关联
        Mat4 m;
        if (r1 <= 0 || r2 <= 0 || !itemTransformMat(em, xf, m)) { ++as.unresolved; continue; }
        int parentRep = r2, childRep = r1;        // 默认：rep_1=子, rep_2=父
        std::map<int, std::pair<int, int> >::const_iterator rp = rrToPds.find(it->first);
        if (rp != rrToPds.end()) {
            const int parentPd = rp->second.first, childPd = rp->second.second;
            std::map<int, int>::const_iterator d1 = repToDef.find(r1), d2 = repToDef.find(r2);
            const bool r1Child  = d1 != repToDef.end() && d1->second == childPd;
            const bool r2Parent = d2 != repToDef.end() && d2->second == parentPd;
            const bool r1Parent = d1 != repToDef.end() && d1->second == parentPd;
            const bool r2Child  = d2 != repToDef.end() && d2->second == childPd;
            if (r1Parent && r2Child) {            // rep_1 是装配体、rep_2 是零件（SolidWorks 常见）
                parentRep = r1; childRep = r2;
                // 不要在这里取逆：ITEM_DEFINED_TRANSFORMATION 的 item1 就是父坐标系里的
                // 放置，item2 是零件自身的基准，P1·P2⁻¹ 已经是「子→父」。
                // 用真实 SolidWorks 2019 装配体核对过：10 个实例的平移与文件里
                // 装配 rep 的 11 个 AXIS2_PLACEMENT_3D 原点逐个相等（10/10），
                // 取逆后全部落在镜像位置。
            } else if (!(r1Child && r2Parent)) {
                ++as.inferred;                    // NAUO 在，但对不上 rep 归属：退回默认
            }
        } else {
            ++as.inferred;
        }
        StepRepEdge e; e.parent = parentRep; e.child = childRep; e.m = m;
        edges.push_back(e);
    }

    // 5) 从根（只做父、不做子）向下累乘；根自身为单位阵。
    //    同一个零件 rep 可以被多个 NAUO 引用（SolidWorks 的铆钉就是 6 个实例），
    //    所以这里累积成"每个 rep 一组变换"，而不是每个 rep 只留一个。
    std::map<int, std::vector<const StepRepEdge*> > children;
    std::set<int> isChild, allReps;
    for (size_t i = 0; i < edges.size(); ++i) {
        children[edges[i].parent].push_back(&edges[i]);
        isChild.insert(edges[i].child);
        allReps.insert(edges[i].parent);
        allReps.insert(edges[i].child);
    }
    std::vector<int> roots;
    for (std::set<int>::const_iterator it = allReps.begin(); it != allReps.end(); ++it)
        if (!isChild.count(*it)) roots.push_back(*it);
    if (roots.empty() && !allReps.empty()) roots.push_back(*allReps.begin());   // 图有环：取一个当根

    struct AsmNode { int rep; Mat4 m; int depth; };
    std::map<int, std::vector<Mat4> > repXform;
    std::vector<AsmNode> stack;
    for (size_t i = 0; i < roots.size(); ++i) {
        repXform[roots[i]].push_back(Mat4());
        AsmNode n; n.rep = roots[i]; n.m = Mat4(); n.depth = 0;
        stack.push_back(n);
    }
    const int MAX_DEPTH = 16;          // 环保护：自引用 NAUO 无限展开的常见坑
    const size_t MAX_INST = 4096;      // 实例上限，防御病态文件
    size_t instCount = 0;
    while (!stack.empty() && instCount < MAX_INST) {
        const AsmNode cur = stack.back(); stack.pop_back();
        std::map<int, std::vector<const StepRepEdge*> >::const_iterator ch = children.find(cur.rep);
        if (ch == children.end()) continue;
        for (size_t i = 0; i < ch->second.size(); ++i) {
            const StepRepEdge& e = *ch->second[i];
            Mat4 childM = cur.m * e.m;                    // 父累计 * 子→父
            if (repXform[e.child].size() >= 64) continue; // 同一 rep 实例数上限
            repXform[e.child].push_back(childM);
            ++as.applied;
            ++instCount;
            if (cur.depth + 1 < MAX_DEPTH) {
                AsmNode n; n.rep = e.child; n.m = childM; n.depth = cur.depth + 1;
                stack.push_back(n);
            }
        }
    }
    as.instances = instCount;

    // 5b) SolidWorks 把几何放在独立的 ADVANCED_BREP_SHAPE_REPRESENTATION 里，
    //     装配图连的却是同一零件的 SHAPE_REPRESENTATION（只有 placement、没有面），
    //     两者由「无变换」的 SHAPE_REPRESENTATION_RELATIONSHIP 关联。沿着这批
    //     关系把变换传播到真正带面的 rep 上，否则装配变换永远作用不到几何。
    std::map<int, std::vector<int> > alias;
    for (EntityMap::const_iterator it = em.begin(); it != em.end(); ++it) {
        int r1 = 0, r2 = 0, xf = 0;
        bool hasXf = false;
        if (!repRelationship(it->second, r1, r2, xf, hasXf)) continue;
        if (hasXf || r1 <= 0 || r2 <= 0) continue;
        alias[r1].push_back(r2);
        alias[r2].push_back(r1);
    }
    {
        std::vector<std::pair<int, Mat4> > seeds;
        for (std::map<int, std::vector<Mat4> >::const_iterator it = repXform.begin();
             it != repXform.end(); ++it)
            for (size_t k = 0; k < it->second.size(); ++k) seeds.push_back(std::make_pair(it->first, it->second[k]));
        for (size_t s = 0; s < seeds.size(); ++s) {
            std::vector<int> frontier(1, seeds[s].first);
            std::set<int> seen;
            seen.insert(seeds[s].first);
            for (int depth = 0; depth < 3 && !frontier.empty(); ++depth) {
                std::vector<int> next;
                for (size_t i = 0; i < frontier.size(); ++i) {
                    std::map<int, std::vector<int> >::const_iterator al = alias.find(frontier[i]);
                    if (al == alias.end()) continue;
                    for (size_t k = 0; k < al->second.size(); ++k) {
                        const int g = al->second[k];
                        if (!seen.insert(g).second) continue;
                        next.push_back(g);
                        if (repFaces.count(g) && repXform[g].size() < 64)
                            repXform[g].push_back(seeds[s].second);
                    }
                }
                frontier = next;
            }
        }
    }

    // 6) face -> 各实例的累计变换
    for (std::map<int, int>::const_iterator fr = faceRep.begin(); fr != faceRep.end(); ++fr) {
        std::map<int, std::vector<Mat4> >::const_iterator x = repXform.find(fr->second);
        if (x == repXform.end() || x->second.empty()) as.faceXform[fr->first].push_back(Mat4());
        else as.faceXform[fr->first] = x->second;
    }
    if (std::getenv("STEP_DEBUG")) {
        for (size_t i = 0; i < edges.size(); ++i)
            std::fprintf(stderr, "STEP_DEBUG edge parent=%d child=%d T=(%.3f,%.3f,%.3f)\n",
                         edges[i].parent, edges[i].child,
                         edges[i].m.m[12], edges[i].m.m[13], edges[i].m.m[14]);
        for (std::map<int, std::vector<Mat4> >::const_iterator it = repXform.begin(); it != repXform.end(); ++it) {
            std::map<int, std::vector<int> >::const_iterator rf = repFaces.find(it->first);
            std::fprintf(stderr, "STEP_DEBUG rep %d faces=%d inst=%d T0=(%.3f,%.3f,%.3f)\n",
                         it->first, rf == repFaces.end() ? 0 : (int)rf->second.size(),
                         (int)it->second.size(),
                         it->second.empty() ? 0.0f : it->second[0].m[12],
                         it->second.empty() ? 0.0f : it->second[0].m[13],
                         it->second.empty() ? 0.0f : it->second[0].m[14]);
        }
    }
    return as;
}

static bool degenerate3(const Vec3& a, const Vec3& b, const Vec3& c) {
    float e1 = length(b-a), e2 = length(c-a);
    float scale = std::max(1.0f, std::max(e1, e2));
    return length(cross(b-a, c-a)) <= 1e-7f * scale * scale;
}

} // anonymous namespace

bool loadSTEP(const std::string& path, Mesh& out, std::string* err) {
    std::ifstream f = openMeshFile(path, std::ios::binary);
    if (!f) {
        if (err) *err = "无法打开 STEP 文件: " + path;
        return false;
    }
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();
    if (text.empty()) {
        if (err) *err = "STEP 文件为空";
        return false;
    }

    EntityMap em = scanEntities(text);
    gStepWarning.clear();
    int skippedSurface = 0;   // 曲面类型不支持（B 样条 / NURBS 等）
    int skippedBound   = 0;   // 面没有可解析的边界
    int skippedLoop    = 0;   // 边界环在参数域解析失败
    if (std::getenv("STEP_DEBUG")) {
        int nFace = 0, nPlane = 0;
        for (EntityMap::const_iterator e = em.begin(); e != em.end(); ++e) {
            if (e->second.name == "ADVANCED_FACE") ++nFace;
            if (e->second.name == "PLANE" || e->second.name == "CYLINDRICAL_SURFACE" ||
                e->second.name == "CONICAL_SURFACE") ++nPlane;
        }
        std::fprintf(stderr, "STEP_DEBUG entities=%d faces=%d surfaces=%d\n", (int)em.size(), nFace, nPlane);
    }
    if (em.empty()) {
        if (err) *err = "STEP 文件中未找到实体定义";
        return false;
    }

    const std::map<int, Vec3> faceColors = buildFaceColors(em);
    const CurveCache curveCache = buildCurveCache(em);
    const StepAssemblyInfo asmInfo = resolveAssembly(em);
    if (std::getenv("STEP_DEBUG"))
        std::fprintf(stderr, "STEP_DEBUG assembly applied=%d inferred=%d unresolved=%d shared=%d mapped=%d\n",
                     asmInfo.applied, asmInfo.inferred, asmInfo.unresolved,
                     asmInfo.sharedFaces, asmInfo.mappedItems);
    Mesh mesh;
    std::vector<Vec3> colors;
    size_t faceCount = 0, triCount = 0;
    bool usedColor = false;

    // 面 × 实例：同一零件被装配图引用多次时，每个实例各出一份几何。
    struct FaceJob { int id; Mat4 xf; };
    std::vector<FaceJob> jobs;
    for (EntityMap::const_iterator it = em.begin(); it != em.end(); ++it) {
        if (it->second.name != "ADVANCED_FACE") continue;
        std::map<int, std::vector<Mat4> >::const_iterator fxIt = asmInfo.faceXform.find(it->first);
        if (fxIt == asmInfo.faceXform.end() || fxIt->second.empty()) {
            FaceJob j; j.id = it->first; j.xf = Mat4(); jobs.push_back(j);
        } else {
            for (size_t k = 0; k < fxIt->second.size(); ++k) {
                FaceJob j; j.id = it->first; j.xf = fxIt->second[k]; jobs.push_back(j);
            }
        }
    }

    for (size_t ji = 0; ji < jobs.size(); ++ji) {
        const int faceId = jobs[ji].id;
        const Mat4 faceXf = jobs[ji].xf;
        if (faceCount >= MAX_FACES || triCount >= MAX_TRIANGLES) break;
        EntityMap::const_iterator it = em.find(faceId);
        if (it == em.end()) continue;
        std::vector<std::string> fa = splitArgs(it->second.args);
        if (fa.size() < 3) continue;
        int surfaceId = parseRef(fa[2]);
        ParamSurface surf;
        if (!buildSurface(em, surfaceId, surf)) {
            ++skippedSurface;
            if (std::getenv("STEP_DEBUG"))
                std::fprintf(stderr, "STEP_DEBUG face %d: surface %d 无法解析 (%s)\n",
                             faceId, surfaceId,
                             getEntity(em, surfaceId) ? getEntity(em, surfaceId)->name.c_str() : "null");
            continue;
        }

        std::vector<int> bounds;
        if (!parseRefList(fa[1], bounds) || bounds.empty()) { ++skippedBound; continue; }

        // 旧夹具可能给出与顶点不一致的 PLANE 法线；这类 POLY_LOOP 直接按三维三角化。
        bool allPoly = true;
        for (size_t b = 0; b < bounds.size(); ++b) {
            const StepEntity* be = getEntity(em, bounds[b]);
            if (!be) { allPoly = false; break; }
            std::vector<std::string> ba = splitArgs(be->args);
            const StepEntity* le = ba.size() >= 2 ? getEntity(em, parseRef(ba[1])) : 0;
            if (!le || le->name != "POLY_LOOP") { allPoly = false; break; }
        }
        if (allPoly) {
            std::vector<Vec3> best;
            for (size_t b = 0; b < bounds.size(); ++b) {
                const StepEntity* be = getEntity(em, bounds[b]);
                std::vector<std::string> ba = splitArgs(be->args);
                std::vector<Vec3> loop3;
                if (ba.size() >= 2 && resolveLoopXYZ(em, parseRef(ba[1]), loop3) && loop3.size() > best.size())
                    best = loop3;
            }
            if (!best.empty()) {
                std::vector<int> tri3;
                ext::triangulatePolygon(best, tri3);
                std::map<int, Vec3>::const_iterator cc = faceColors.find(faceId);
                bool hasC = cc != faceColors.end();
                Vec3 col = hasC ? cc->second : Vec3(1,1,1);
                const bool flip3 = fa.size() >= 4 && ext::lower(fa[3]).find('f') != std::string::npos;
                for (size_t t = 0; t + 2 < tri3.size(); t += 3) {
                    int a = tri3[t], b1 = tri3[t+1], c = tri3[t+2];
                    if (a < 0 || b1 < 0 || c < 0 || (size_t)a >= best.size() ||
                        (size_t)b1 >= best.size() || (size_t)c >= best.size()) continue;
                    if (flip3) std::swap(b1, c);
                    if (degenerate3(best[a], best[b1], best[c])) continue;
                    uint32_t base = (uint32_t)mesh.pos.size();
                    mesh.pos.push_back(xformPoint(faceXf, best[a]));
                    mesh.pos.push_back(xformPoint(faceXf, best[b1]));
                    mesh.pos.push_back(xformPoint(faceXf, best[c]));
                    mesh.idx.push_back(base); mesh.idx.push_back(base+1); mesh.idx.push_back(base+2);
                    colors.push_back(col); colors.push_back(col); colors.push_back(col);
                    if (hasC) usedColor = true;
                    ++triCount;
                }
            }
            continue;
        }

        std::vector<std::vector<DVec2> > loops;
        for (size_t b = 0; b < bounds.size(); ++b) {
            const StepEntity* be = getEntity(em, bounds[b]);
            if (!be || (be->name != "FACE_BOUND" && be->name != "FACE_OUTER_BOUND")) continue;
            std::vector<std::string> ba = splitArgs(be->args);
            if (ba.size() < 2) continue;
            std::vector<DVec2> loop;
            int loopId = parseRef(ba[1]);
            if (!resolveLoopUV(em, surf, loopId, surfaceId, curveCache, loop)) {
                if (std::getenv("STEP_DEBUG")) {
                    const StepEntity* le = getEntity(em, loopId);
                    std::fprintf(stderr, "STEP_DEBUG loop %d: %s args=%s\n", loopId,
                                 le ? le->name.c_str() : "null", le ? le->args.c_str() : "");
                }
            } else loops.push_back(loop);
        }
        if (loops.empty()) {
            // B 样条面可能反投影直接失败：走三维兜底
            if (surf.kind == 5) {
                std::vector<std::vector<Vec3> > loops3d;
                for (size_t b = 0; b < bounds.size(); ++b) {
                    const StepEntity* be = getEntity(em, bounds[b]);
                    if (!be || (be->name != "FACE_BOUND" && be->name != "FACE_OUTER_BOUND")) continue;
                    std::vector<std::string> ba = splitArgs(be->args);
                    if (ba.size() < 2) continue;
                    std::vector<Vec3> l3;
                    if (resolveLoopXYZEdges(em, parseRef(ba[1]), curveCache, l3)) loops3d.push_back(l3);
                }
                const bool flip3 = fa.size() >= 4 && ext::lower(fa[3]).find('f') != std::string::npos;
                std::map<int, Vec3>::const_iterator c3 = faceColors.find(faceId);
                const bool has3 = c3 != faceColors.end();
                const int add3 = emitFaceTriangles3D(loops3d, faceXf, flip3, has3,
                                                    has3 ? c3->second : Vec3(1,1,1),
                                                    mesh, colors, usedColor);
                if (add3 > 0) { triCount += add3; ++faceCount; continue; }
            }
            ++skippedLoop;
            if (std::getenv("STEP_DEBUG"))
                std::fprintf(stderr, "STEP_DEBUG face %d: 无可用环 (bounds=%d)\n",
                             faceId, (int)bounds.size());
            continue;
        }

        // B 样条面退化校验：把 uv 环映射回三维算面积，与真实三维边界面积对不上
        // （秩 1 窄带会把整个环压成一条线）就改用三维兜底。
        if (surf.kind == 5) {
            double areaUV = 0.0, areaXYZ = 0.0;
            std::vector<std::vector<Vec3> > loops3d;
            for (size_t l = 0; l < loops.size(); ++l) {
                Vec3 n(0,0,0);
                for (size_t i = 0; i < loops[l].size(); ++i) {
                    const Vec3 a = surfacePoint(surf, loops[l][i]);
                    const Vec3 b = surfacePoint(surf, loops[l][(i+1) % loops[l].size()]);
                    n = n + cross(a, b);
                }
                areaUV += length(n) * 0.5;
            }
            for (size_t b = 0; b < bounds.size(); ++b) {
                const StepEntity* be = getEntity(em, bounds[b]);
                if (!be || (be->name != "FACE_BOUND" && be->name != "FACE_OUTER_BOUND")) continue;
                std::vector<std::string> ba = splitArgs(be->args);
                if (ba.size() < 2) continue;
                std::vector<Vec3> l3;
                if (!resolveLoopXYZEdges(em, parseRef(ba[1]), curveCache, l3)) continue;
                Vec3 n(0,0,0);
                for (size_t i = 0; i < l3.size(); ++i)
                    n = n + cross(l3[i], l3[(i+1) % l3.size()]);
                areaXYZ += length(n) * 0.5;
                loops3d.push_back(l3);
            }
            const double ref = std::max(areaXYZ, 1e-9);
            if (areaUV < 0.75 * ref || areaUV > 1.5 * ref) {
                const bool flip3 = fa.size() >= 4 && ext::lower(fa[3]).find('f') != std::string::npos;
                std::map<int, Vec3>::const_iterator c3 = faceColors.find(faceId);
                const bool has3 = c3 != faceColors.end();
                const int add3 = emitFaceTriangles3D(loops3d, faceXf, flip3, has3,
                                                    has3 ? c3->second : Vec3(1,1,1),
                                                    mesh, colors, usedColor);
                if (std::getenv("STEP_DEBUG"))
                    std::fprintf(stderr, "STEP_DEBUG face %d: B 样条退化，三维兜底 areaUV=%.4f areaXYZ=%.4f → %d 面\n",
                                 faceId, areaUV, areaXYZ, add3);
                if (add3 > 0) { triCount += add3; ++faceCount; continue; }
            }
        }

        // 圆柱侧面在参数域是矩形（整圆边 + 缝边），UV 耳切容易退化成 0/3 面。
        // 参考 OCCT BRepMesh：直接按参数域网格生成三角形，绕序由面朝向决定。
        if ((surf.kind == 1 || surf.kind == 3 || surf.kind == 4) && loops.size() == 1) {
            double uMin=1e30,uMax=-1e30,vMin=1e30,vMax=-1e30;
            for (size_t i=0;i<loops[0].size();++i) {
                uMin=std::min(uMin,loops[0][i].x); uMax=std::max(uMax,loops[0][i].x);
                vMin=std::min(vMin,loops[0][i].y); vMax=std::max(vMax,loops[0][i].y);
            }
            double uSpan=uMax-uMin, vSpan=vMax-vMin;
            if (uSpan > 5.8 && uSpan < 7.0 && vSpan > 0.1) {
                int nu=(int)std::ceil(uSpan/0.09);
                nu=std::max(32,std::min(nu,128));
                int nv=std::max(1,(int)std::ceil(vSpan/0.4));
                nv=std::min(nv,12);
                const bool flip = fa.size()>=4 && ext::lower(fa[3]).find('f')!=std::string::npos;
                std::map<int,Vec3>::const_iterator cc=faceColors.find(faceId);
                bool hasC=cc!=faceColors.end();
                Vec3 col=hasC?cc->second:Vec3(1,1,1);
                for (int iu=0; iu<nu; ++iu) {
                    double u0=uMin+uSpan*(double)iu/(double)nu;
                    double u1=uMin+uSpan*(double)(iu+1)/(double)nu;
                    for (int iv=0; iv<nv; ++iv) {
                        double v0=vMin+vSpan*(double)iv/(double)nv;
                        double v1=vMin+vSpan*(double)(iv+1)/(double)nv;
                        Vec3 a=surfacePoint(surf,DVec2(u0,v0));
                        Vec3 b=surfacePoint(surf,DVec2(u1,v0));
                        Vec3 c=surfacePoint(surf,DVec2(u1,v1));
                        Vec3 d=surfacePoint(surf,DVec2(u0,v1));
                        Vec3 quads[2][3];
                        if (flip) { quads[0][0]=a; quads[0][1]=c; quads[0][2]=b;
                                    quads[1][0]=a; quads[1][1]=d; quads[1][2]=c; }
                        else      { quads[0][0]=a; quads[0][1]=b; quads[0][2]=c;
                                    quads[1][0]=a; quads[1][1]=c; quads[1][2]=d; }
                        for (int q=0;q<2;++q) {
                            if (degenerate3(quads[q][0],quads[q][1],quads[q][2])) continue;
                            uint32_t base=(uint32_t)mesh.pos.size();
                            for (int k=0;k<3;++k) mesh.pos.push_back(quads[q][k]);
                            mesh.idx.push_back(base); mesh.idx.push_back(base+1); mesh.idx.push_back(base+2);
                            colors.push_back(col); colors.push_back(col); colors.push_back(col);
                            if (hasC) usedColor=true;
                            ++triCount;
                        }
                    }
                }
                continue;
            }
        }

        // 面积最大的环是外环，其余为孔；统一方向：外环 CCW，孔 CW
        size_t outer = 0;
        double outerArea = 0;
        for (size_t i = 0; i < loops.size(); ++i) {
            double a = std::fabs(signedArea(loops[i]));
            if (a > outerArea) { outerArea = a; outer = i; }
        }
        if (std::getenv("STEP_DEBUG") && surf.kind == 5) {
            std::fprintf(stderr, "STEP_DEBUG bsface %d: loops=%d 域 u[%.4f,%.4f] v[%.4f,%.4f] 网 %dx%d deg %d,%d",
                         faceId, (int)loops.size(), surf.u0, surf.u1, surf.v0, surf.v1,
                         surf.nU, surf.nV, surf.degU, surf.degV);
            for (size_t i = 0; i < loops.size(); ++i)
                std::fprintf(stderr, " [L%d n=%d area=%.4g]", (int)i, (int)loops[i].size(),
                             signedArea(loops[i]));
            std::fprintf(stderr, "\n");
        }
        if (outerArea < 1e-12) {
            if (std::getenv("STEP_DEBUG"))
                std::fprintf(stderr, "STEP_DEBUG face %d: 外环面积过小 %.6g\n", faceId, outerArea);
            continue;
        }
        if (signedArea(loops[outer]) < 0) std::reverse(loops[outer].begin(), loops[outer].end());
        std::vector<std::vector<DVec2> > holes;
        for (size_t i = 0; i < loops.size(); ++i) {
            if (i == outer) continue;
            if (signedArea(loops[i]) > 0) std::reverse(loops[i].begin(), loops[i].end());
            holes.push_back(loops[i]);
        }
        std::vector<DVec2> poly = bridgeHoles(loops[outer], holes);
        if (std::getenv("STEP_DEBUG") && !holes.empty()) {
            std::fprintf(stderr, "STEP_DEBUG face %d: outer=%d area=%.3f holes=%d",
                         faceId, (int)loops[outer].size(), signedArea(loops[outer]), (int)holes.size());
            for (size_t h = 0; h < holes.size(); ++h)
                std::fprintf(stderr, " [h%d n=%d area=%.3f]", (int)h, (int)holes[h].size(), signedArea(holes[h]));
            std::fprintf(stderr, " poly=%d area=%.3f\n", (int)poly.size(), signedArea(poly));
        }
        if (signedArea(poly) < 0) std::reverse(poly.begin(), poly.end());
        if (poly.size() < 3) continue;

        std::vector<Vec3> pv(poly.size());
        for (size_t i = 0; i < poly.size(); ++i) pv[i] = Vec3((float)poly[i].x, (float)poly[i].y, 0.0f);
        std::vector<int> tri;
        ext::triangulatePolygon(pv, tri);
        if (std::getenv("STEP_DEBUG") && !holes.empty()) {
            double sum = 0;
            for (size_t q = 0; q + 2 < tri.size(); q += 3) {
                const DVec2& a = poly[tri[q]];
                const DVec2& b = poly[tri[q+1]];
                const DVec2& c = poly[tri[q+2]];
                sum += ((b.x-a.x)*(c.y-a.y) - (b.y-a.y)*(c.x-a.x)) * 0.5;
            }
            std::fprintf(stderr, "STEP_DEBUG face %d: triangles=%d 面积和=%.3f\n",
                         faceId, (int)(tri.size()/3), sum);
        }
        if (tri.size() < 3 || tri.size() % 3 != 0) continue;

        std::map<int, Vec3>::const_iterator ci = faceColors.find(faceId);
        const bool hasColor = ci != faceColors.end();
        const Vec3 faceCol = hasColor ? ci->second : Vec3(1,1,1);
        const bool flip = ext::lower(fa[3]).find('f') != std::string::npos;
        bool added = false;
        double faceVol = 0.0;

        for (size_t t = 0; t + 2 < tri.size(); t += 3) {
            if (triCount >= MAX_TRIANGLES) break;
            int i0 = tri[t], i1 = tri[t+1], i2 = tri[t+2];
            if (i0 < 0 || i1 < 0 || i2 < 0 ||
                (size_t)i0 >= poly.size() || (size_t)i1 >= poly.size() || (size_t)i2 >= poly.size()) continue;
            double area2 = (poly[i1].x-poly[i0].x)*(poly[i2].y-poly[i0].y)
                         - (poly[i1].y-poly[i0].y)*(poly[i2].x-poly[i0].x);
            if (std::fabs(area2) < 1e-12) continue;   // 桥接产生的退化三角形
            if (area2 < 0) std::swap(i1, i2);
            if (flip) std::swap(i1, i2);
            Vec3 p0 = xformPoint(faceXf, surfacePoint(surf, poly[i0]));
            Vec3 p1 = xformPoint(faceXf, surfacePoint(surf, poly[i1]));
            Vec3 p2 = xformPoint(faceXf, surfacePoint(surf, poly[i2]));
            if (degenerate3(p0, p1, p2)) continue;
            faceVol += dot(p0, cross(p1, p2)) / 6.0;
            if (mesh.pos.size() > 0xFFFFFFFFull - 3) break;
            uint32_t base = (uint32_t)mesh.pos.size();
            mesh.pos.push_back(p0);
            mesh.pos.push_back(p1);
            mesh.pos.push_back(p2);
            mesh.idx.push_back(base);
            mesh.idx.push_back(base+1);
            mesh.idx.push_back(base+2);
            colors.push_back(faceCol);
            colors.push_back(faceCol);
            colors.push_back(faceCol);
            if (hasColor) usedColor = true;
            ++triCount;
            added = true;
        }
        if (std::getenv("STEP_DEBUG"))
            std::fprintf(stderr, "STEP_DEBUG face %d surface=%d loops=%d tri=%d vol=%.4f flag=%s\n",
                         faceId, surfaceId, (int)loops.size(), (int)(tri.size()/3), faceVol, fa[3].c_str());
        if (added) ++faceCount;
    }

    // 单位换算：英制 STEP 若不换算会整体差 25.4 倍
    const double unitScale = stepUnitToMM(text);
    if (std::fabs(unitScale - 1.0) > 1e-9) {
        for (size_t i = 0; i < mesh.pos.size(); ++i) mesh.pos[i] = mesh.pos[i] * (float)unitScale;
    }

    // 装配：能应用就应用；应用不了的必须说清楚，不能假装位置正确
    if (asmInfo.mappedItems > 0) {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "STEP 有 %d 个 MAPPED_ITEM 实例未展开（同一零件多处引用只会显示一次）", asmInfo.mappedItems);
        appendStepWarning(buf);
    }
    if (asmInfo.unresolved > 0) {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "STEP 有 %d 处装配变换无法解析（非 ITEM_DEFINED_TRANSFORMATION 或缺少 placement），相对位置未应用",
                      asmInfo.unresolved);
        appendStepWarning(buf);
    }
    if (asmInfo.sharedFaces > 0) {
        char buf[256];
        std::snprintf(buf, sizeof(buf), "STEP 有 %d 个面被多个表示共用，实例化未展开", asmInfo.sharedFaces);
        appendStepWarning(buf);
    }
    if (asmInfo.inferred > 0 && asmInfo.applied > 0) {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "STEP 有 %d 处装配方向按默认顺序推断（缺少 NAUO 或与 rep 归属不一致）", asmInfo.inferred);
        appendStepWarning(buf);
    }

    // 部分成功不能再静默：明确告诉用户丢了多少面、为什么丢
    const int skippedTotal = skippedSurface + skippedBound + skippedLoop;
    if (skippedTotal > 0) {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "STEP 有 %d 个面未导入（曲面不支持 %d / 无边界 %d / 环解析失败 %d），模型不完整",
                      skippedTotal, skippedSurface, skippedBound, skippedLoop);
        appendStepWarning(buf);
    }

    if (mesh.pos.empty()) {
        // 区分两种「没有面」：文件本身只有装配结构（几何在外部引用零件里），
        // 还是一样的有面但都解析失败。前者在 SolidWorks「仅导出装配结构」时很常见。
        int nFaceEntity = 0;
        for (EntityMap::const_iterator it = em.begin(); it != em.end(); ++it)
            if (it->second.name == "ADVANCED_FACE" || it->second.name == "FACE_SURFACE") ++nFaceEntity;
        if (err) {
            if (nFaceEntity == 0)
                *err = "STEP 里没有几何面：只有装配结构，零件几何在外部引用文件中"
                       "（SolidWorks 导出时请选择包含零件几何，或改用「保存为零件」）";
            else
                *err = "STEP 导入失败：找到 " + std::to_string(nFaceEntity) +
                       " 个面但都无法三角化（当前支持 PLANE / CYLINDRICAL / CONICAL / " +
                       "SPHERICAL / TOROIDAL，B 样条曲面暂不支持）";
        }
        return false;
    }
    if (usedColor) mesh.col = colors;
    mesh.computeNormals();
    out = mesh;
    return true;
}
