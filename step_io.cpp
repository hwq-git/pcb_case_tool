#include "ext_formats.h"
#include "ext_common.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

// ISO 10303-21 (STEP) 只读加载器：仅支持由 POLY_LOOP / EDGE_LOOP 描述的
// 平面面片 B-rep 子集。解析策略是先把全文扫描成 #id -> (ENTITY, args) 表，
// 再从 ADVANCED_FACE 出发沿引用链取出有序顶点环并三角化。
namespace {

struct StepEntity {
    std::string name;
    std::string args;
    StepEntity() {}
    StepEntity(const std::string& n, const std::string& a) : name(n), args(a) {}
};

typedef std::map<int, StepEntity> EntityMap;

const size_t MAX_FACES     = 2000000;   // 防御：避免恶意文件爆内存
const size_t MAX_TRIANGLES = 8000000;

// ---------- 基础工具 ----------

static std::string upperName(const std::string& s) {
    std::string r(s);
    for (size_t i = 0; i < r.size(); ++i)
        r[i] = (char)std::toupper((unsigned char)r[i]);
    return r;
}

static bool isNameChar(char c) {
    return std::isalnum((unsigned char)c) != 0 || c == '_';
}

// 跳过空白与 STEP 注释 /* ... */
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

static bool finitePoint(const Vec3& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

static bool samePoint(const Vec3& a, const Vec3& b) {
    return std::fabs(a.x - b.x) <= 1e-5f &&
           std::fabs(a.y - b.y) <= 1e-5f &&
           std::fabs(a.z - b.z) <= 1e-5f;
}

static bool degenerateTri(const Vec3& a, const Vec3& b, const Vec3& c) {
    float e1 = length(b - a), e2 = length(c - a);
    float scale = std::max(1.0f, std::max(e1, e2));
    return length(cross(b - a, c - a)) <= 1e-7f * scale * scale;
}

static std::string unquote(const std::string& s) {
    std::string t = ext::trim(s);
    if (t.size() >= 2 && t[0] == '\'' && t[t.size() - 1] == '\'')
        t = t.substr(1, t.size() - 2);
    std::string r;
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] == '\'' && i + 1 < t.size() && t[i + 1] == '\'') { r.push_back('\''); ++i; }
        else r.push_back(t[i]);
    }
    return r;
}

// ---------- 正向实体扫描器（带括号嵌套计数与字符串状态） ----------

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
        size_t ns = j;
        while (j < s.size() && isNameChar(s[j])) ++j;
        if (j == ns) { i = j; continue; }         // 复杂实体实例 #n=(A(...)B(...)); 跳过
        std::string name = upperName(s.substr(ns, j - ns));
        skipSpace(s, j);
        if (j >= s.size() || s[j] != '(') { i = j; continue; }

        int depth = 0;
        bool inStr = false;
        size_t as = j + 1;
        size_t k = j;
        bool closed = false;
        for (; k < s.size(); ++k) {
            char c = s[k];
            if (inStr) {
                if (c == '\'') {
                    if (k + 1 < s.size() && s[k + 1] == '\'') { ++k; continue; } // STEP 转义 ''
                    inStr = false;
                }
                continue;
            }
            if (c == '\'') { inStr = true; continue; }
            if (c == '/' && k + 1 < s.size() && s[k + 1] == '*') {
                size_t e = s.find("*/", k + 2);
                if (e == std::string::npos) { k = s.size(); break; }
                k = e + 1; continue;
            }
            if (c == '(') ++depth;
            else if (c == ')') {
                --depth;
                if (depth == 0) { closed = true; break; }
            }
        }
        if (!closed) break;                        // 文件截断
        std::string args = s.substr(as, k - as);
        size_t semi = k + 1;
        skipSpace(s, semi);
        if (semi < s.size() && s[semi] == ';') {
            em[(int)id] = StepEntity(name, args);
            i = semi + 1;
        } else {
            i = k + 1;
        }
    }
    return em;
}

// 按顶层逗号切分参数（忽略嵌套括号与字符串内的逗号）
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
    if (*end) return -1;
    return (int)v;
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
    std::string inner = t.substr(1, t.size() - 2);
    if (ext::trim(inner).empty()) return true;
    std::vector<std::string> parts = splitArgs(inner);
    for (size_t i = 0; i < parts.size(); ++i) {
        int id = parseRef(parts[i]);
        if (id < 0) return false;
        out.push_back(id);
    }
    return true;
}

static bool parseXYZ(const std::string& s, Vec3& v) {
    std::string t = ext::trim(s);
    if (t.size() < 2 || t[0] != '(' || t[t.size() - 1] != ')') return false;
    std::vector<std::string> p = splitArgs(t.substr(1, t.size() - 2));
    if (p.size() != 3) return false;
    double d[3];
    for (int i = 0; i < 3; ++i) {
        char* end = 0;
        d[i] = std::strtod(p[i].c_str(), &end);
        while (*end && std::isspace((unsigned char)*end)) ++end;
        if (end == p[i].c_str() || *end || !std::isfinite(d[i])) return false;
    }
    v = Vec3((float)d[0], (float)d[1], (float)d[2]);
    return finitePoint(v);
}

static const StepEntity* getEntity(const EntityMap& em, int id) {
    if (id < 0) return 0;
    EntityMap::const_iterator it = em.find(id);
    return it == em.end() ? 0 : &it->second;
}

// ---------- 引用链解析 ----------

// VERTEX_POINT -> CARTESIAN_POINT -> Vec3
static bool resolvePoint(const EntityMap& em, int vpId, Vec3& out, std::set<int>& stack) {
    if (vpId < 0 || !stack.insert(vpId).second) return false;
    const StepEntity* vp = getEntity(em, vpId);
    bool ok = false;
    if (vp && vp->name == "VERTEX_POINT") {
        std::vector<std::string> a = splitArgs(vp->args);
        if (a.size() >= 2) {
            const StepEntity* cp = getEntity(em, parseRef(a[1]));
            if (cp && cp->name == "CARTESIAN_POINT") {
                std::vector<std::string> ca = splitArgs(cp->args);
                if (ca.size() >= 2) ok = parseXYZ(ca[1], out);
            }
        }
    }
    stack.erase(vpId);
    return ok;
}

// POLY_LOOP / VERTEX_LOOP：一串 EDGE_VERTEX 即为有序顶点
static bool resolveEdgeVertexChain(const EntityMap& em, const std::vector<int>& evs,
                                   std::vector<Vec3>& pts, std::set<int>& stack) {
    pts.clear();
    for (size_t i = 0; i < evs.size(); ++i) {
        const StepEntity* ev = getEntity(em, evs[i]);
        if (!ev || ev->name != "EDGE_VERTEX" || !stack.insert(evs[i]).second) {
            pts.clear(); return false;
        }
        std::vector<std::string> a = splitArgs(ev->args);
        Vec3 p;
        bool ok = a.size() >= 2 && resolvePoint(em, parseRef(a[1]), p, stack);
        stack.erase(evs[i]);
        if (!ok) { pts.clear(); return false; }
        pts.push_back(p);
    }
    return !pts.empty();
}

// EDGE_LOOP：ORIENTED_EDGE / EDGE_CURVE 首尾相接成环
static bool resolveEdgeCurveChain(const EntityMap& em, const std::vector<int>& edges,
                                  std::vector<Vec3>& pts, std::set<int>& stack) {
    pts.clear();
    bool have = false;
    Vec3 cur;
    for (size_t i = 0; i < edges.size(); ++i) {
        const StepEntity* member = getEntity(em, edges[i]);
        if (!member || !stack.insert(edges[i]).second) { pts.clear(); return false; }

        int edgeId = -1;
        bool reverse = false;
        if (member->name == "EDGE_CURVE") {
            edgeId = edges[i];
        } else if (member->name == "ORIENTED_EDGE") {
            std::vector<std::string> ma = splitArgs(member->args);
            if (ma.size() >= 4) edgeId = parseRef(ma[3]);
            if (ma.size() >= 5)
                reverse = ext::lower(ma[4]).find('f') != std::string::npos;
        }

        Vec3 p1, p2;
        bool ok = false;
        const StepEntity* ec = getEntity(em, edgeId);
        if (ec && ec->name == "EDGE_CURVE") {
            std::vector<std::string> ea = splitArgs(ec->args);
            if (ea.size() >= 3)
                ok = resolvePoint(em, parseRef(ea[1]), p1, stack) &&
                     resolvePoint(em, parseRef(ea[2]), p2, stack);
        }
        stack.erase(edges[i]);
        if (!ok || !finitePoint(p1) || !finitePoint(p2)) { pts.clear(); return false; }
        if (reverse) std::swap(p1, p2);

        if (!have) { pts.push_back(p1); cur = p1; have = true; }
        if (samePoint(cur, p1)) { pts.push_back(p2); cur = p2; }
        else if (samePoint(cur, p2)) { pts.push_back(p1); cur = p1; }
        else { pts.push_back(p1); pts.push_back(p2); cur = p2; }
    }
    if (pts.size() >= 2 && samePoint(pts.front(), pts.back())) pts.pop_back();
    return have;
}

static bool resolveLoopPoints(const EntityMap& em, int loopId,
                              std::vector<Vec3>& pts, std::set<int>& stack) {
    pts.clear();
    if (loopId < 0 || !stack.insert(loopId).second) return false;
    const StepEntity* lp = getEntity(em, loopId);
    bool ok = false;
    if (lp) {
        std::vector<std::string> a = splitArgs(lp->args);
        if (lp->name == "POLY_LOOP" && a.size() >= 2) {
            std::vector<int> evs;
            if (parseRefList(a[1], evs)) ok = resolveEdgeVertexChain(em, evs, pts, stack);
        } else if (lp->name == "VERTEX_LOOP" && a.size() >= 2) {
            // 退化环（单点），后续因点数不足 3 自然被跳过
            std::vector<int> evs(1, parseRef(a[1]));
            ok = resolveEdgeVertexChain(em, evs, pts, stack);
        } else if (lp->name == "EDGE_LOOP" && a.size() >= 2) {
            std::vector<int> edges;
            if (parseRefList(a[1], edges)) ok = resolveEdgeCurveChain(em, edges, pts, stack);
        }
    }
    stack.erase(loopId);
    if (!ok) pts.clear();
    return ok;
}

// ---------- 可选颜色 ----------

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

// 从表现样式节点出发沿任意引用链找颜色节点（深度受限、带访问集）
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
                char* end = 0;
                rgb[k] = std::strtod(a[k + 1].c_str(), &end);
                if (end == a[k + 1].c_str() || !std::isfinite(rgb[k])) { ok = false; break; }
                if (rgb[k] > 1.0) rgb[k] /= 255.0;   // 容忍 0..255 写法
                if (rgb[k] < 0.0) rgb[k] = 0.0;
                if (rgb[k] > 1.0) rgb[k] = 1.0;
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
        if (findColorInGraph(em, refs[i], color, visited, depth + 1)) return true;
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
    if (em.empty()) {
        if (err) *err = "STEP 文件中未找到实体定义：仅支持由 POLY_LOOP/EDGE_LOOP 描述的平面面片，曲面 B-rep 暂不支持";
        return false;
    }

    const std::map<int, Vec3> faceColors = buildFaceColors(em);

    Mesh mesh;
    std::vector<Vec3> colors;
    size_t faceCount = 0, triCount = 0;
    bool usedColor = false;

    for (EntityMap::const_iterator it = em.begin(); it != em.end(); ++it) {
        if (it->second.name != "ADVANCED_FACE") continue;
        if (faceCount >= MAX_FACES || triCount >= MAX_TRIANGLES) break;
        const int faceId = it->first;

        std::vector<std::string> a = splitArgs(it->second.args);
        if (a.size() < 2) continue;
        std::vector<int> bounds;
        if (!parseRefList(a[1], bounds) || bounds.empty()) continue;

        // 优先取外环；否则取第一个能用的 bound
        int boundId = -1;
        for (size_t b = 0; b < bounds.size(); ++b) {
            const StepEntity* be = getEntity(em, bounds[b]);
            if (be && be->name == "FACE_OUTER_BOUND") { boundId = bounds[b]; break; }
        }
        if (boundId < 0) boundId = bounds[0];
        const StepEntity* be = getEntity(em, boundId);
        if (!be || (be->name != "FACE_BOUND" && be->name != "FACE_OUTER_BOUND")) continue;
        std::vector<std::string> ba = splitArgs(be->args);
        if (ba.size() < 2) continue;

        std::set<int> stack;
        std::vector<Vec3> pts;
        if (!resolveLoopPoints(em, parseRef(ba[1]), pts, stack)) continue;

        // 去掉连续重复点与闭合重复点；NaN/Inf 直接丢弃整个面
        std::vector<Vec3> clean;
        bool bad = false;
        for (size_t i = 0; i < pts.size(); ++i) {
            if (!finitePoint(pts[i])) { bad = true; break; }
            if (clean.empty() || !samePoint(clean.back(), pts[i])) clean.push_back(pts[i]);
        }
        if (bad || clean.size() < 3) continue;
        if (samePoint(clean.front(), clean.back())) clean.pop_back();
        if (clean.size() < 3) continue;

        std::vector<int> tri;
        ext::triangulatePolygon(clean, tri);
        if (tri.size() < 3 || tri.size() % 3 != 0) continue;
        bool badTri = false;
        for (size_t t = 0; t < tri.size(); ++t)
            if (tri[t] < 0 || (size_t)tri[t] >= clean.size()) { badTri = true; break; }
        if (badTri) continue;

        std::map<int, Vec3>::const_iterator ci = faceColors.find(faceId);
        const bool hasColor = ci != faceColors.end();
        const Vec3 faceCol = hasColor ? ci->second : Vec3(1, 1, 1);
        bool added = false;

        for (size_t t = 0; t < tri.size(); t += 3) {
            if (triCount >= MAX_TRIANGLES) break;
            const Vec3& p0 = clean[tri[t]];
            const Vec3& p1 = clean[tri[t + 1]];
            const Vec3& p2 = clean[tri[t + 2]];
            if (degenerateTri(p0, p1, p2)) continue;
            if (mesh.pos.size() > 0xFFFFFFFFull - 3) break;
            uint32_t base = (uint32_t)mesh.pos.size();
            mesh.pos.push_back(p0);
            mesh.pos.push_back(p1);
            mesh.pos.push_back(p2);
            mesh.idx.push_back(base);
            mesh.idx.push_back(base + 1);
            mesh.idx.push_back(base + 2);
            colors.push_back(faceCol);
            colors.push_back(faceCol);
            colors.push_back(faceCol);
            if (hasColor) usedColor = true;
            ++triCount;
            added = true;
        }
        if (added) ++faceCount;
    }

    if (mesh.pos.empty()) {
        if (err) *err = "STEP 导入失败：仅支持由 POLY_LOOP/EDGE_LOOP 描述的平面面片，曲面 B-rep 暂不支持（未找到可三角化的平面面）";
        return false;
    }

    if (usedColor) mesh.col = colors;
    mesh.computeNormals();
    out = mesh;
    return true;
}
