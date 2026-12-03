// ============================================================================
// PCB Case Tool - 3D 打印切片（纯几何，无图形依赖）
// 沿项目坐标 Y 轴（高度）逐层切网格：三角形-平面求交 → 线段缝合为环 →
// 角平分线偏移生成外壳圈 → 旋转扫描线生成内部填充 → G-code / SVG / DXF 导出。
// 不引入任何第三方几何库；所有算法对封闭网格与常见非封闭 STL 都做了容错。
// ============================================================================
#include "slicer.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <utility>

static const float STITCH_EPS = 1.0e-4f;   // 端点缝合量化精度
static const float DUP_EPS    = 1.0e-5f;   // 交点去重精度
static const int   MAX_LAYERS = 5000;      // 防止异常配置把内存吃光

static void appendf(std::string& s, const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    s += buf;
}

// ---------------- 三角形 / 水平面求交 ----------------
static bool sliceTriangleAtY(const Vec3& a, const Vec3& b, const Vec3& c,
                             float y, Vec3& p0, Vec3& p1) {
    const Vec3 v[3] = { a, b, c };
    Vec3 hits[3];
    int n = 0;
    for (int i = 0; i < 3; ++i) {
        const Vec3& p = v[i];
        const Vec3& q = v[(i + 1) % 3];
        const bool pa = p.y >= y, qa = q.y >= y;
        if (pa == qa) continue;
        const float t = (y - p.y) / (q.y - p.y);
        Vec3 h = p + (q - p) * t;
        h.y = y;                       // 抹掉浮点残差，保证同层端点共面
        bool dup = false;
        for (int k = 0; k < n; ++k)
            if (length(h - hits[k]) < DUP_EPS) { dup = true; break; }
        if (!dup && n < 3) hits[n++] = h;
    }
    if (n < 2) return false;
    // 顶点恰在截面上时可能得到 3 个交点，取距离最远的一对作为边
    float best = -1.0f;
    int bi = 0, bj = 1;
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j) {
            float d = length(hits[i] - hits[j]);
            if (d > best) { best = d; bi = i; bj = j; }
        }
    if (best <= DUP_EPS) return false;
    p0 = hits[bi]; p1 = hits[bj];
    return true;
}

// ---------------- 线段缝合为闭环 ----------------
typedef std::pair<int64_t, int64_t> Key2;
static Key2 keyOf(const Vec3& p) {
    return Key2((int64_t)std::llround(p.x / STITCH_EPS),
                (int64_t)std::llround(p.z / STITCH_EPS));
}
struct CutSeg { Vec3 a, b; bool used; CutSeg() : used(false) {} };

static std::vector<SlicePath> stitchSegments(std::vector<CutSeg>& segs) {
    std::map<Key2, std::vector<int> > ends;
    for (size_t i = 0; i < segs.size(); ++i) {
        ends[keyOf(segs[i].a)].push_back((int)i);
        ends[keyOf(segs[i].b)].push_back((int)i);
    }
    std::vector<SlicePath> paths;
    for (size_t s = 0; s < segs.size(); ++s) {
        if (segs[s].used) continue;
        SlicePath path;
        const Vec3 start = segs[s].a;
        Vec3 cur = segs[s].b;
        path.pts.push_back(start);
        path.pts.push_back(cur);
        segs[s].used = true;
        const Key2 kStart = keyOf(start);
        for (;;) {
            bool found = false;
            std::vector<int>& cand = ends[keyOf(cur)];
            for (size_t t = 0; t < cand.size(); ++t) {
                const int id = cand[t];
                if (segs[id].used) continue;
                const Vec3 nxt = (keyOf(segs[id].a) == keyOf(cur))
                               ? segs[id].b : segs[id].a;
                segs[id].used = true;
                // 闭合时不要再追加起点：重复点会让偏移的角平分线退化成零向量
                if (keyOf(nxt) == kStart) { cur = nxt; path.closed = true; }
                else { cur = nxt; path.pts.push_back(cur); }
                found = true;
                break;
            }
            if (!found || path.closed) break;
        }
        if (path.pts.size() >= 2) paths.push_back(path);
    }
    return paths;
}

// ---------------- even-odd 点在多边形内 ----------------
static bool pointInPaths(const std::vector<SlicePath>& paths, float x, float z) {
    bool inside = false;
    for (size_t i = 0; i < paths.size(); ++i) {
        const std::vector<Vec3>& p = paths[i].pts;
        const size_t n = p.size();
        if (n < 3) continue;
        for (size_t j = 0; j < n; ++j) {
            const Vec3& a = p[j];
            const Vec3& b = p[(j + 1) % n];
            if ((a.z > z) != (b.z > z)) {
                const float xc = a.x + (z - a.z) / (b.z - a.z) * (b.x - a.x);
                if (x > xc) inside = !inside;
            }
        }
    }
    return inside;
}

// 去掉三角形对角线在截面上留下的共线点：否则角平分线法会在这些点上产生
// 不均匀的偏移（相邻边长很短时步长被误限制），外壳圈会出现锯齿。
static void simplifyCollinear(SlicePath& path) {
    std::vector<Vec3> src = path.pts;
    if (path.closed && src.size() > 1 && keyOf(src.front()) == keyOf(src.back()))
        src.pop_back();
    const size_t n = src.size();
    if (n < 3) { path.pts = src; path.closed = false; return; }
    std::vector<Vec3> out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        const Vec3& prev = src[(i + n - 1) % n];
        const Vec3& cur  = src[i];
        const Vec3& next = src[(i + 1) % n];
        const Vec3 e0 = cur - prev, e1 = next - cur;
        const float len = length(e0) * length(e1);
        const float cr = std::fabs(e0.x * e1.z - e0.z * e1.x);
        if (len > 1e-8f && cr / len < 0.01f) continue;   // 约 0.6° 以内视为共线
        out.push_back(cur);
    }
    if (out.size() >= 3) path.pts = out;
}

// ---------------- 轮廓向内偏移（角平分线法） ----------------
static float signedAreaXZ(const std::vector<Vec3>& p) {
    float a = 0.0f;
    const size_t n = p.size();
    for (size_t i = 0; i < n; ++i) {
        const Vec3& q = p[(i + 1) % n];
        a += p[i].x * q.z - q.x * p[i].z;
    }
    return a * 0.5f;
}
// 单个闭合环的点包含测试（XZ 平面，射线法），用于判断环的嵌套深度
static bool pointInPath(const SlicePath& p, float x, float z) {
    const size_t n = p.pts.size();
    if (n < 3) return false;
    bool inside = false;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const float xi = p.pts[i].x, zi = p.pts[i].z;
        const float xj = p.pts[j].x, zj = p.pts[j].z;
        if (((zi > z) != (zj > z)) && (x < (xj - xi) * (z - zi) / (zj - zi) + xi))
            inside = !inside;
    }
    return inside;
}

// 线段相交（不含共享端点），用于检测偏移后的自交
static bool segCross(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) {
    const double rx = b.x - a.x, rz = b.z - a.z;
    const double sx = d.x - c.x, sz = d.z - c.z;
    const double den = rx * sz - rz * sx;
    if (std::fabs(den) < 1e-12) return false;
    const double qx = c.x - a.x, qz = c.z - a.z;
    const double t = (qx * sz - qz * sx) / den;
    const double u = (qx * rz - qz * rx) / den;
    return t > 1e-6 && t < 1.0 - 1e-6 && u > 1e-6 && u < 1.0 - 1e-6;
}

static bool pathSelfIntersects(const SlicePath& p) {
    const size_t n = p.pts.size();
    if (n < 4) return false;
    const size_t segs = p.closed ? n : n - 1;
    for (size_t i = 0; i < segs; ++i) {
        for (size_t j = i + 1; j < segs; ++j) {
            // 相邻边共享端点，跳过
            if (j == i + 1 || (p.closed && i == 0 && j == segs - 1)) continue;
            if (segCross(p.pts[i], p.pts[(i + 1) % n], p.pts[j], p.pts[(j + 1) % n]))
                return true;
        }
    }
    return false;
}

static SlicePath offsetPathRaw(const SlicePath& src, float inset, bool isHole) {
    SlicePath out;
    out.closed = src.closed;
    const size_t n = src.pts.size();
    if (n < 3) return src;
    const float orient = signedAreaXZ(src.pts) >= 0.0f ? 1.0f : -1.0f;
    for (size_t i = 0; i < n; ++i) {
        const Vec3& prev = src.pts[(i + n - 1) % n];
        const Vec3& cur  = src.pts[i];
        const Vec3& next = src.pts[(i + 1) % n];
        const Vec3 e0 = normalize(cur - prev);
        const Vec3 e1 = normalize(next - cur);
        Vec3 n0(-e0.z, 0.0f, e0.x);   // (x,z) 平面的左法线
        Vec3 n1(-e1.z, 0.0f, e1.x);
        if (orient < 0.0f) { n0 = n0 * -1.0f; n1 = n1 * -1.0f; }
        Vec3 bis = n0 + n1;
        if (length(bis) < 1e-5f) { out.pts.push_back(cur); continue; }
        bis = normalize(bis);
        float d = inset / std::max(dot(bis, n0), 0.25f);
        // 尖角处限制步长，避免偏移线飞出模型；退化边则不限制，防止整点不偏移
        const float edgeLimit = std::min(length(cur - prev), length(next - cur)) * 0.4f;
        if (edgeLimit > 1e-5f) d = std::min(d, edgeLimit);
        // bis 指向该环自身内部；孔环的材料在自身外部，所以方向取反
        if (isHole) bis = bis * -1.0f;
        out.pts.push_back(cur + bis * d);
    }
    return out;
}

// 偏移后若自交（尖角/窄槽/薄壁常见），逐步减小偏移量；仍失败则退回原轮廓，
// 宁可少一圈外壳，也不生成刺状自交线。
static SlicePath offsetPath(const SlicePath& src, float inset, bool isHole=false) {
    float d = inset;
    for (int attempt = 0; attempt < 4; ++attempt) {
        SlicePath r = offsetPathRaw(src, d, isHole);
        if (!pathSelfIntersects(r)) return r;
        d *= 0.5f;
    }
    return src;
}

// ---------------- 旋转扫描线填充 ----------------
static std::vector<SlicePath> infillAtSpacing(const std::vector<SlicePath>& outlines,
                                              float y, float spacing, float inset,
                                              float angleRad) {
    std::vector<SlicePath> result;
    const float ca = std::cos(angleRad), sa = std::sin(angleRad);
    struct Edge { float u0, v0, u1, v1; };
    std::vector<Edge> edges;
    float uMin = 1e30f, uMax = -1e30f;
    for (size_t i = 0; i < outlines.size(); ++i) {
        const std::vector<Vec3>& p = outlines[i].pts;
        const size_t n = p.size();
        if (n < 2) continue;
        for (size_t j = 0; j < n; ++j) {
            const Vec3& a = p[j];
            const Vec3& b = p[(j + 1) % n];
            Edge e;
            e.u0 =  a.x * ca + a.z * sa;  e.v0 = -a.x * sa + a.z * ca;
            e.u1 =  b.x * ca + b.z * sa;  e.v1 = -b.x * sa + b.z * ca;
            if (std::fabs(e.u1 - e.u0) < 1e-9f) continue;
            edges.push_back(e);
            uMin = std::min(uMin, std::min(e.u0, e.u1));
            uMax = std::max(uMax, std::max(e.u0, e.u1));
        }
    }
    if (edges.empty() || spacing <= 0.0f || uMax <= uMin) return result;
    for (float u = uMin + spacing * 0.5f; u < uMax; u += spacing) {
        std::vector<float> vs;
        for (size_t i = 0; i < edges.size(); ++i) {
            const Edge& e = edges[i];
            if ((e.u0 <= u && e.u1 > u) || (e.u1 <= u && e.u0 > u)) {
                const float t = (u - e.u0) / (e.u1 - e.u0);
                vs.push_back(e.v0 + t * (e.v1 - e.v0));
            }
        }
        if (vs.size() < 2) continue;
        std::sort(vs.begin(), vs.end());
        for (size_t k = 0; k + 1 < vs.size(); k += 2) {
            float v0 = vs[k] + inset;
            float v1 = vs[k + 1] - inset;
            if (v1 - v0 < spacing * 0.6f) continue;
            SlicePath path;
            path.closed = false;
            path.pts.push_back(Vec3(u * ca - v0 * sa, y, u * sa + v0 * ca));
            path.pts.push_back(Vec3(u * ca - v1 * sa, y, u * sa + v1 * ca));
            result.push_back(path);
        }
    }
    return result;
}

// 判断层 i 的某点是否为顶/底面附近：上/下 solidLayers 层处若无材料，需打印实心。
static bool solidAt(const std::vector<SliceLayer>& layers, int idx,
                    float x, float z, int solidLayers) {
    const int n = (int)layers.size();
    const int lo = idx - solidLayers, hi = idx + solidLayers;
    const bool hasBelow = (lo >= 0) ? pointInPaths(layers[lo].outlines, x, z) : false;
    const bool hasAbove = (hi < n) ? pointInPaths(layers[hi].outlines, x, z) : false;
    return !hasBelow || !hasAbove;
}

// ---------------- ini 参数 ----------------
static std::string trimStr(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return std::string();
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool loadSliceConfig(const std::string& path, SliceConfig& cfg, std::string* err) {
    std::ifstream f = openMeshFile(path, std::ios::in);
    if (!f.good()) {
        if (err) *err = "无法打开配置: " + path;
        return false;
    }
    std::string line;
    while (std::getline(f, line)) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trimStr(line.substr(0, eq));
        const std::string val = trimStr(line.substr(eq + 1));
        if (val.empty() || val[0] == '#' || val[0] == ';') continue;
        if      (key == "slice_layer_height")     cfg.layerHeight     = (float)std::atof(val.c_str());
        else if (key == "slice_line_width")       cfg.lineWidth       = (float)std::atof(val.c_str());
        else if (key == "slice_shells")           cfg.shellCount      = std::atoi(val.c_str());
        else if (key == "slice_infill")           cfg.infillDensity   = (float)std::atof(val.c_str());
        else if (key == "slice_angle")            cfg.infillAngle     = (float)std::atof(val.c_str());
        else if (key == "slice_solid_layers")     cfg.solidLayers     = std::atoi(val.c_str());
        else if (key == "slice_filament")         cfg.filamentDiameter= (float)std::atof(val.c_str());
        else if (key == "slice_print_speed")      cfg.printSpeed      = (float)std::atof(val.c_str());
        else if (key == "slice_travel_speed")     cfg.travelSpeed     = (float)std::atof(val.c_str());
        else if (key == "slice_hotend_temp")      cfg.hotendTemp      = (float)std::atof(val.c_str());
        else if (key == "slice_bed_temp")         cfg.bedTemp         = (float)std::atof(val.c_str());
        else if (key == "slice_center_xy")        cfg.centerXY        = (val == "1" || val == "true" || val == "yes");
    }
    return true;
}

// ---------------- 主流程 ----------------
bool sliceMesh(const Mesh& mesh, const SliceConfig& cfg, SliceResult& out, std::string* err) {
    out = SliceResult();
    out.cfg = cfg;
    out.srcTris = mesh.triCount();
    meshBounds(mesh, out.lo, out.hi);
    const float height = out.hi.y - out.lo.y;
    if (out.srcTris == 0 || height <= 1e-6f) {
        if (err) *err = "网格为空或在高度方向没有厚度";
        return false;
    }
    if (cfg.layerHeight < 0.01f || cfg.layerHeight > 5.0f) {
        if (err) *err = "层高应在 0.01 ~ 5 mm 之间";
        return false;
    }
    const int n = (int)std::ceil(height / cfg.layerHeight);
    if (n < 1 || n > MAX_LAYERS) {
        if (err) *err = "层数超过上限（" + std::to_string(MAX_LAYERS) + "），请调大层高";
        return false;
    }

    for (int i = 0; i < n; ++i) {
        float y = out.lo.y + (i + 0.5f) * cfg.layerHeight;
        if (y >= out.hi.y) y = out.hi.y - 1e-4f;   // 最后一层中心不能越出模型
        SliceLayer layer;
        layer.index = i;
        layer.y = y;
        layer.solid = (i < cfg.solidLayers || i >= n - cfg.solidLayers);

        std::vector<CutSeg> segs;
        for (size_t t = 0; t + 2 < mesh.idx.size(); t += 3) {
            Vec3 p0, p1;
            if (sliceTriangleAtY(mesh.pos[mesh.idx[t]], mesh.pos[mesh.idx[t + 1]],
                                 mesh.pos[mesh.idx[t + 2]], y, p0, p1)) {
                CutSeg s; s.a = p0; s.b = p1;
                segs.push_back(s);
            }
        }
        layer.outlines = stitchSegments(segs);
        for (size_t k = 0; k < layer.outlines.size(); ++k)
            simplifyCollinear(layer.outlines[k]);
        out.layers.push_back(layer);
    }

    const float angleRad = cfg.infillAngle * 3.14159265f / 180.0f;
    const float shellInset = std::max(0, cfg.shellCount) * cfg.lineWidth;
    const float denseSpacing = cfg.lineWidth * 0.8f;
    const float sparseSpacing = cfg.lineWidth / std::max(0.02f, cfg.infillDensity);
    for (size_t i = 0; i < out.layers.size(); ++i) {
        SliceLayer& layer = out.layers[i];
        // 外壳圈：逐圈向内偏移。孔环（嵌套深度为奇数）需向实体侧、即向外偏移。
        for (int k = 0; k < cfg.shellCount; ++k) {
            for (size_t j = 0; j < layer.outlines.size(); ++j) {
                int depth = 0;
                const Vec3& rep = layer.outlines[j].pts[0];
                for (size_t o = 0; o < layer.outlines.size(); ++o) {
                    if (o == j) continue;
                    if (pointInPath(layer.outlines[o], rep.x, rep.z)) ++depth;
                }
                SlicePath sp = offsetPath(layer.outlines[j], (k + 0.5f) * cfg.lineWidth,
                                          (depth % 2) == 1);
                sp.closed = layer.outlines[j].closed;
                layer.shells.push_back(sp);
            }
        }
        std::vector<SlicePath> dense = infillAtSpacing(layer.outlines, layer.y,
                                                       denseSpacing, 0.0f, angleRad);
        std::vector<SlicePath> sparse;
        if (cfg.infillDensity < 0.999f)
            sparse = infillAtSpacing(layer.outlines, layer.y,
                                     sparseSpacing, shellInset, angleRad);
        for (size_t k = 0; k < dense.size(); ++k) {
            const Vec3& a = dense[k].pts[0];
            const Vec3& b = dense[k].pts[1];
            const float mx = (a.x + b.x) * 0.5f, mz = (a.z + b.z) * 0.5f;
            if (layer.solid || solidAt(out.layers, (int)i, mx, mz, cfg.solidLayers))
                layer.infill.push_back(dense[k]);
        }
        for (size_t k = 0; k < sparse.size(); ++k) {
            const Vec3& a = sparse[k].pts[0];
            const Vec3& b = sparse[k].pts[1];
            const float mx = (a.x + b.x) * 0.5f, mz = (a.z + b.z) * 0.5f;
            if (!layer.solid && !solidAt(out.layers, (int)i, mx, mz, cfg.solidLayers))
                layer.infill.push_back(sparse[k]);
        }
    }
    return true;
}

// ---------------- G-code ----------------
std::string buildGCode(const SliceResult& s) {
    const SliceConfig& cfg = s.cfg;
    std::string g;
    g.reserve(1 << 20);
    appendf(g, "; PCB Case Tool - generated G-code\n");
    appendf(g, "; source triangles: %zu, layers: %zu\n", s.srcTris, s.layers.size());
    appendf(g, "; model Y -> printer Z, model X/Z -> printer X/Y\n");
    appendf(g, "; layer %.3f mm, line %.3f mm, shells %d, infill %.0f%%\n",
            cfg.layerHeight, cfg.lineWidth, cfg.shellCount, cfg.infillDensity * 100.0f);
    appendf(g, "G21\nG90\nM82\n");
    appendf(g, "M140 S%.0f\nM190 S%.0f\nM104 S%.0f\nM109 S%.0f\n",
            cfg.bedTemp, cfg.bedTemp, cfg.hotendTemp, cfg.hotendTemp);
    appendf(g, "G28\nG0 Z10 F%.0f\n", cfg.travelSpeed * 60.0f);

    const float cx = (s.lo.x + s.hi.x) * 0.5f;
    const float cz = (s.lo.z + s.hi.z) * 0.5f;
    const float filamentArea = 3.14159265f * cfg.filamentDiameter * cfg.filamentDiameter * 0.25f;
    const float printF = cfg.printSpeed * 60.0f;
    const float travelF = cfg.travelSpeed * 60.0f;
    float e = 0.0f;
    bool havePos = false;
    float lastX = 0.0f, lastY = 0.0f;

    const auto emitMove = [&](const Vec3& p, bool extrusion) {
        const float gx = cfg.centerXY ? p.x - cx : p.x;
        const float gy = cfg.centerXY ? p.z - cz : p.z;
        if (extrusion && havePos) {
            const float d = std::sqrt((gx - lastX) * (gx - lastX) + (gy - lastY) * (gy - lastY));
            if (d > 1e-6f)
                e += d * cfg.lineWidth * cfg.layerHeight / filamentArea;
            appendf(g, "G1 X%.3f Y%.3f E%.5f F%.0f\n", gx, gy, e, printF);
        } else {
            appendf(g, "G0 X%.3f Y%.3f F%.0f\n", gx, gy, travelF);
        }
        lastX = gx; lastY = gy; havePos = true;
    };

    for (size_t i = 0; i < s.layers.size(); ++i) {
        const SliceLayer& layer = s.layers[i];
        float z = s.lo.y + (float)(i + 1) * cfg.layerHeight;
        if (z > s.hi.y) z = s.hi.y;
        appendf(g, ";LAYER:%d%s\n", layer.index, layer.solid ? " (solid)" : "");
        appendf(g, "G1 Z%.3f F%.0f\n", z, travelF * 0.5f);
        for (size_t k = 0; k < layer.shells.size(); ++k) {
            const std::vector<Vec3>& p = layer.shells[k].pts;
            if (p.size() < 2) continue;
            emitMove(p[0], false);
            for (size_t j = 1; j < p.size(); ++j) emitMove(p[j], true);
            if (layer.shells[k].closed) emitMove(p[0], true);
        }
        for (size_t k = 0; k < layer.infill.size(); ++k) {
            const std::vector<Vec3>& p = layer.infill[k].pts;
            if (p.size() < 2) continue;
            emitMove(p[0], false);
            emitMove(p[1], true);
        }
    }
    appendf(g, "M104 S0\nM140 S0\nG0 Z10\nG28 X Y\nM84\n");
    return g;
}

bool saveGCode(const std::string& path, const SliceResult& slices, std::string* err) {
    if (slices.layers.empty()) { if (err) *err = "没有可导出的切片层"; return false; }
    std::ofstream f = saveMeshFile(path, std::ios::out | std::ios::binary);
    if (!f.good()) { if (err) *err = "无法写入文件: " + path; return false; }
    const std::string g = buildGCode(slices);
    f.write(g.data(), (std::streamsize)g.size());
    f.close();
    if (!f.good()) { if (err) *err = "写入 G-code 时出错: " + path; return false; }
    return true;
}

// ---------------- SVG（单文件多图层） ----------------
bool saveSliceSVG(const std::string& path, const SliceResult& slices, std::string* err) {
    if (slices.layers.empty()) { if (err) *err = "没有可导出的切片层"; return false; }
    const float minX = slices.lo.x - 2.0f;
    const float w = (slices.hi.x - slices.lo.x) + 4.0f;
    const float d = (slices.hi.z - slices.lo.z) + 4.0f;
    std::string s;
    appendf(s, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    appendf(s, "<svg xmlns=\"http://www.w3.org/2000/svg\" version=\"1.1\" ");
    appendf(s, "width=\"%.3fmm\" height=\"%.3fmm\" viewBox=\"%.3f %.3f %.3f %.3f\">\n",
            w, d, minX, -slices.hi.z - 2.0f, w, d);
    appendf(s, "<!-- PCB Case Tool slice outlines; 1 unit = 1 mm; layers bottom to top -->\n");
    for (size_t i = 0; i < slices.layers.size(); ++i) {
        const SliceLayer& layer = slices.layers[i];
        appendf(s, "  <g id=\"layer-%d\" inkscape:label=\"layer_%d\" fill=\"none\" stroke=\"#000000\" stroke-width=\"0.2\">\n",
                layer.index, layer.index);
        for (size_t k = 0; k < layer.outlines.size(); ++k) {
            const std::vector<Vec3>& p = layer.outlines[k].pts;
            if (p.size() < 2) continue;
            appendf(s, "    <path d=\"M %.4f %.4f", p[0].x, -p[0].z);
            for (size_t j = 1; j < p.size(); ++j)
                appendf(s, " L %.4f %.4f", p[j].x, -p[j].z);
            if (layer.outlines[k].closed) s += " Z";
            s += "\"/>\n";
        }
        s += "  </g>\n";
    }
    s += "</svg>\n";
    std::ofstream f = saveMeshFile(path, std::ios::out | std::ios::binary);
    if (!f.good()) { if (err) *err = "无法写入文件: " + path; return false; }
    f.write(s.data(), (std::streamsize)s.size());
    f.close();
    return f.good();
}

// ---------------- DXF（AC1015 LWPOLYLINE，每层一个图层） ----------------
bool saveSliceDXF(const std::string& path, const SliceResult& slices, std::string* err) {
    if (slices.layers.empty()) { if (err) *err = "没有可导出的切片层"; return false; }
    std::string s;
    s += "0\nSECTION\n2\nHEADER\n9\n$ACADVER\n1\nAC1015\n0\nENDSEC\n";
    s += "0\nSECTION\n2\nENTITIES\n";
    for (size_t i = 0; i < slices.layers.size(); ++i) {
        const SliceLayer& layer = slices.layers[i];
        char layername[64];
        std::snprintf(layername, sizeof(layername), "LAYER_%d", layer.index);
        for (size_t k = 0; k < layer.outlines.size(); ++k) {
            const std::vector<Vec3>& p = layer.outlines[k].pts;
            if (p.size() < 2) continue;
            s += "0\nLWPOLYLINE\n8\n";
            s += layername;
            appendf(s, "\n90\n%zu\n70\n%d\n", p.size(), layer.outlines[k].closed ? 1 : 0);
            for (size_t j = 0; j < p.size(); ++j)
                appendf(s, "10\n%.5f\n20\n%.5f\n", p[j].x, -p[j].z);
        }
    }
    s += "0\nENDSEC\n0\nEOF\n";
    std::ofstream f = saveMeshFile(path, std::ios::out | std::ios::binary);
    if (!f.good()) { if (err) *err = "无法写入文件: " + path; return false; }
    f.write(s.data(), (std::streamsize)s.size());
    f.close();
    return f.good();
}
