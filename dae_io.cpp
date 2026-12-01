// COLLADA 1.4/1.5 (.dae) 只读加载器：常见静态网格子集。
// 仅依赖 ext_common 的轻量 XML 树与项目自身的 Mat4/Vec3；贴图复用 texture_io。
#include "ext_formats.h"
#include "ext_common.h"
#include "texture_io.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

static const float DAE_PI = 3.14159265358979323846f;

static std::string stripHash(const std::string& s) {
    std::string r = ext::trim(s);
    if (!r.empty() && r[0] == '#') r.erase(0, 1);
    return r;
}

static int toInt(const std::string& s, int def) {
    if (s.empty()) return def;
    return std::atoi(s.c_str());
}

// COLLADA 数值以空白分隔；逗号仅作容错。
static std::vector<float> parseFloats(const std::string& text) {
    std::string s = text;
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] == ',') s[i] = ' ';
    std::vector<float> out;
    std::istringstream is(s);
    std::string tok;
    while (is >> tok) {
        char* end = 0;
        double v = std::strtod(tok.c_str(), &end);
        if (end && *end == 0) out.push_back((float)v);
    }
    return out;
}

static std::vector<int> parseInts(const std::string& text) {
    std::string s = text;
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] == ',') s[i] = ' ';
    std::vector<int> out;
    std::istringstream is(s);
    std::string tok;
    while (is >> tok) {
        char* end = 0;
        long v = std::strtol(tok.c_str(), &end, 10);
        if (end && *end == 0) out.push_back((int)v);
    }
    return out;
}

// 只取直接子节点，避免 collect() 递归把深层同名节点混入。
static void directChildren(const ext::XmlNode& n, const std::string& name,
                           std::vector<const ext::XmlNode*>& out) {
    for (size_t i = 0; i < n.children.size(); ++i)
        if (n.children[i].name == name) out.push_back(&n.children[i]);
}

// ---------- source / input ----------
struct DaeSource {
    std::vector<float> data;
    int stride;   // accessor stride（每个顶点的分量数）
    int offset;   // accessor offset
    DaeSource() : stride(1), offset(0) {}
};

struct DaeInput {
    std::string semantic;  // 小写
    std::string source;    // 已去掉 '#'
    int offset;
    int set;
    DaeInput() : offset(0), set(0) {}
};

static DaeInput readInput(const ext::XmlNode& n) {
    DaeInput in;
    in.semantic = ext::lower(n.attrOr("semantic"));
    in.source = stripHash(n.attrOr("source"));
    in.offset = toInt(n.attrOr("offset", "0"), 0);
    in.set = toInt(n.attrOr("set", "0"), 0);
    return in;
}

static void collectSources(const ext::XmlNode& mesh,
                           std::map<std::string, DaeSource>& out) {
    std::vector<const ext::XmlNode*> srcs;
    mesh.collect("source", srcs);
    for (size_t i = 0; i < srcs.size(); ++i) {
        const ext::XmlNode& s = *srcs[i];
        std::string id = s.attrOr("id");
        if (id.empty()) continue;
        const ext::XmlNode* fa = s.find("float_array");
        if (!fa) continue;
        DaeSource ds;
        ds.data = parseFloats(ext::nodeText(fa));
        const ext::XmlNode* tc = s.find("technique_common");
        const ext::XmlNode* acc = tc ? tc->find("accessor") : 0;
        if (acc) {
            ds.stride = toInt(acc->attrOr("stride", "1"), 1);
            ds.offset = toInt(acc->attrOr("offset", "0"), 0);
        }
        if (ds.stride <= 0) ds.stride = 1;
        if (ds.offset < 0) ds.offset = 0;
        out[id] = ds;
    }
}

struct DaeVertices {
    std::vector<DaeInput> inputs;
};

static void collectVertices(const ext::XmlNode& mesh,
                            std::map<std::string, DaeVertices>& out) {
    std::vector<const ext::XmlNode*> vs;
    mesh.collect("vertices", vs);
    for (size_t i = 0; i < vs.size(); ++i) {
        const ext::XmlNode& v = *vs[i];
        std::string id = v.attrOr("id");
        if (id.empty()) continue;
        DaeVertices dv;
        for (size_t j = 0; j < v.children.size(); ++j)
            if (v.children[j].name == "input")
                dv.inputs.push_back(readInput(v.children[j]));
        out[id] = dv;
    }
}

// VERTEX 语义是对 <vertices> 的间接引用，解析时展开为实际通道。
struct ResolvedInput {
    std::string semantic;
    int pOffset;          // primitive 的 <p> 中每个角点的偏移
    int vOffset;          // vertices 内部 input 的偏移（非 VERTEX 为 0）
    int set;
    const DaeSource* src; // 指向 sources map 中的元素，仅在解析期间有效
    ResolvedInput() : pOffset(0), vOffset(0), set(0), src(0) {}
};

static void resolveInputs(const std::vector<DaeInput>& prim,
                          const std::map<std::string, DaeSource>& sources,
                          const std::map<std::string, DaeVertices>& vertices,
                          std::vector<ResolvedInput>& out) {
    out.clear();
    for (size_t i = 0; i < prim.size(); ++i) {
        const DaeInput& in = prim[i];
        if (in.semantic == "vertex") {
            std::map<std::string, DaeVertices>::const_iterator vit = vertices.find(in.source);
            if (vit == vertices.end()) continue;
            const std::vector<DaeInput>& vis = vit->second.inputs;
            for (size_t j = 0; j < vis.size(); ++j) {
                std::map<std::string, DaeSource>::const_iterator sit = sources.find(vis[j].source);
                if (sit == sources.end()) continue;
                ResolvedInput ri;
                ri.semantic = vis[j].semantic;
                ri.pOffset = in.offset;
                ri.vOffset = vis[j].offset;
                ri.set = vis[j].set;
                ri.src = &sit->second;
                out.push_back(ri);
            }
        } else {
            std::map<std::string, DaeSource>::const_iterator sit = sources.find(in.source);
            if (sit == sources.end()) continue;
            ResolvedInput ri;
            ri.semantic = in.semantic;
            ri.pOffset = in.offset;
            ri.vOffset = 0;
            ri.set = in.set;
            ri.src = &sit->second;
            out.push_back(ri);
        }
    }
}

// ---------- 变换矩阵 ----------
static Vec3 applyPoint(const Mat4& m, const Vec3& p) {
    return Vec3(m.m[0]*p.x + m.m[4]*p.y + m.m[8]*p.z  + m.m[12],
                m.m[1]*p.x + m.m[5]*p.y + m.m[9]*p.z  + m.m[13],
                m.m[2]*p.x + m.m[6]*p.y + m.m[10]*p.z + m.m[14]);
}
// 法线只取左上 3x3，忽略平移
static Vec3 applyDir(const Mat4& m, const Vec3& p) {
    return Vec3(m.m[0]*p.x + m.m[4]*p.y + m.m[8]*p.z,
                m.m[1]*p.x + m.m[5]*p.y + m.m[9]*p.z,
                m.m[2]*p.x + m.m[6]*p.y + m.m[10]*p.z);
}

// COLLADA <matrix> 为行主序 16 个 double；项目 Mat4 为列主序，需转置。
static Mat4 readMatrix(const ext::XmlNode& n) {
    Mat4 m;
    std::vector<float> v = parseFloats(ext::nodeText(&n));
    if (v.size() < 16) return m;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            m.m[c*4 + r] = v[(size_t)r*4 + (size_t)c];
    return m;
}

static Mat4 readTranslate(const ext::XmlNode& n) {
    std::vector<float> v = parseFloats(ext::nodeText(&n));
    float x = v.size() > 0 ? v[0] : 0.0f;
    float y = v.size() > 1 ? v[1] : 0.0f;
    float z = v.size() > 2 ? v[2] : 0.0f;
    return Mat4::translate(x, y, z);
}

static Mat4 readScale(const ext::XmlNode& n) {
    std::vector<float> v = parseFloats(ext::nodeText(&n));
    float x = v.size() > 0 ? v[0] : 1.0f;
    float y = v.size() > 1 ? v[1] : 1.0f;
    float z = v.size() > 2 ? v[2] : 1.0f;
    return Mat4::scale(x, y, z);
}

// <rotate x y z angle>，angle 为度，绕任意轴（Rodrigues）。
static Mat4 readRotate(const ext::XmlNode& n) {
    std::vector<float> v = parseFloats(ext::nodeText(&n));
    Mat4 m;
    if (v.size() < 4) return m;
    float rad = v[3] * DAE_PI / 180.0f;
    float c = std::cos(rad), s = std::sin(rad), t = 1.0f - c;
    Vec3 axis = normalize(Vec3(v[0], v[1], v[2]));
    float x = axis.x, y = axis.y, z = axis.z;
    // 列主序：m[col*4+row] = R[row][col]
    m.m[0]  = t*x*x + c;      m.m[4]  = t*x*y - s*z;    m.m[8]  = t*x*z + s*y;
    m.m[1]  = t*x*y + s*z;    m.m[5]  = t*y*y + c;      m.m[9]  = t*y*z - s*x;
    m.m[2]  = t*x*z - s*y;    m.m[6]  = t*y*z + s*x;    m.m[10] = t*z*z + c;
    return m;
}

// 节点内变换按文档顺序复合（靠后的变换更靠近几何体）。
static Mat4 nodeLocal(const ext::XmlNode& node) {
    Mat4 m;
    for (size_t i = 0; i < node.children.size(); ++i) {
        const ext::XmlNode& c = node.children[i];
        Mat4 t;
        if (c.name == "matrix") t = readMatrix(c);
        else if (c.name == "translate") t = readTranslate(c);
        else if (c.name == "rotate") t = readRotate(c);
        else if (c.name == "scale") t = readScale(c);
        else continue;
        m = m * t;
    }
    return m;
}

// ---------- 材质 / 贴图链 ----------
struct DaeContext {
    std::map<std::string, const ext::XmlNode*> geometries;
    std::map<std::string, std::string> images;         // image id -> init_from
    std::map<std::string, std::string> materialEffect; // material id -> effect id
    std::map<std::string, Vec3> effectColor;           // effect id -> diffuse color
    std::map<std::string, std::string> effectTexPath;  // effect id -> image 相对路径
    std::string daeDir;
    std::string firstTexPath;                          // 第一张代表性贴图（绝对路径）
    std::vector<std::string> unsupported;              // 遇到的不支持 primitive 类型
    Mesh* out;
    bool allHaveNormal;
    DaeContext() : out(0), allHaveNormal(true) {}
};

static Vec3 parseColor(const std::string& text) {
    std::vector<float> v = parseFloats(text);
    if (v.size() >= 3) return Vec3(v[0], v[1], v[2]);
    return Vec3(1, 1, 1);
}

static std::string dirName(const std::string& p) {
    size_t s = p.find_last_of("\\/");
    return s == std::string::npos ? std::string() : p.substr(0, s + 1);
}

static std::string makeAbsolute(const std::string& dir, const std::string& rel) {
    std::string r = ext::trim(rel);
    if (r.empty()) return std::string();
    if (r.compare(0, 7, "file://") == 0) r = r.substr(7);
    if (!r.empty() && r[0] == '/') return r;                       // POSIX 绝对路径
    if (r.size() > 1 && r[1] == ':') return r;                     // Windows 盘符绝对路径
    for (size_t i = 0; i < r.size(); ++i)
        if (r[i] == '\\') r[i] = '/';
    return dir + r;
}

static void parseMaterials(const ext::XmlNode& collada, DaeContext& ctx) {
    std::vector<const ext::XmlNode*> libs;

    // images: id -> init_from 路径
    directChildren(collada, "library_images", libs);
    for (size_t i = 0; i < libs.size(); ++i) {
        std::vector<const ext::XmlNode*> imgs;
        directChildren(*libs[i], "image", imgs);
        for (size_t j = 0; j < imgs.size(); ++j) {
            std::string id = imgs[j]->attrOr("id");
            const ext::XmlNode* init = imgs[j]->find("init_from");
            if (id.empty() || !init) continue;
            ctx.images[id] = ext::nodeText(init);
        }
    }

    // effects: diffuse color 与 texture(texture sampler, texcoord set)
    libs.clear();
    directChildren(collada, "library_effects", libs);
    for (size_t i = 0; i < libs.size(); ++i) {
        std::vector<const ext::XmlNode*> effects;
        directChildren(*libs[i], "effect", effects);
        for (size_t j = 0; j < effects.size(); ++j) {
            const ext::XmlNode& eff = *effects[j];
            std::string eid = eff.attrOr("id");
            if (eid.empty()) continue;

            std::map<std::string, std::string> surfaceImage, samplerSurface;
            std::vector<const ext::XmlNode*> nps;
            eff.collect("newparam", nps);
            for (size_t k = 0; k < nps.size(); ++k) {
                const ext::XmlNode& np = *nps[k];
                std::string sid = np.attrOr("sid");
                if (sid.empty()) continue;
                const ext::XmlNode* surf = np.find("surface");
                if (surf) {
                    const ext::XmlNode* init = surf->find("init_from");
                    if (init) surfaceImage[sid] = ext::nodeText(init);
                }
                const ext::XmlNode* samp = np.find("sampler2D");
                if (samp) {
                    const ext::XmlNode* src = samp->find("source");
                    if (src) samplerSurface[sid] = ext::nodeText(src);
                }
            }

            std::vector<const ext::XmlNode*> shaders;
            eff.collect("lambert", shaders);
            eff.collect("phong", shaders);
            eff.collect("blinn", shaders);
            for (size_t k = 0; k < shaders.size(); ++k) {
                const ext::XmlNode* diff = shaders[k]->find("diffuse");
                if (!diff) continue;
                const ext::XmlNode* color = diff->find("color");
                if (color) ctx.effectColor[eid] = parseColor(ext::nodeText(color));
                const ext::XmlNode* tex = diff->find("texture");
                if (!tex) continue;
                std::string sampler = stripHash(tex->attrOr("texture"));
                std::string imageId;
                std::map<std::string, std::string>::const_iterator sit = samplerSurface.find(sampler);
                if (sit != samplerSurface.end()) {
                    std::map<std::string, std::string>::const_iterator iit = surfaceImage.find(sit->second);
                    if (iit != surfaceImage.end()) imageId = iit->second;
                }
                if (imageId.empty() && ctx.images.count(sampler)) imageId = sampler;
                std::map<std::string, std::string>::const_iterator imgIt = ctx.images.find(imageId);
                if (imgIt != ctx.images.end() && !imgIt->second.empty())
                    ctx.effectTexPath[eid] = imgIt->second;
            }
        }
    }

    // materials: id -> effect id
    libs.clear();
    directChildren(collada, "library_materials", libs);
    for (size_t i = 0; i < libs.size(); ++i) {
        std::vector<const ext::XmlNode*> mats;
        directChildren(*libs[i], "material", mats);
        for (size_t j = 0; j < mats.size(); ++j) {
            std::string mid = mats[j]->attrOr("id");
            const ext::XmlNode* ie = mats[j]->find("instance_effect");
            if (mid.empty() || !ie) continue;
            ctx.materialEffect[mid] = stripHash(ie->attrOr("url"));
        }
    }
}

// ---------- primitive 解析 ----------
struct Corner {
    Vec3 pos;
    Vec3 nor;
    Vec2 uv;
    Vec3 col;
    bool hasPos, hasNor, hasUV, hasCol;
    Corner() : hasPos(false), hasNor(false), hasUV(false), hasCol(false) {}
};

static Corner readCorner(const std::vector<int>& p, size_t corner, int stride,
                         const std::vector<ResolvedInput>& inputs,
                         int uvSet, int colorSet) {
    Corner c;
    for (size_t k = 0; k < inputs.size(); ++k) {
        const ResolvedInput& ri = inputs[k];
        if (ri.pOffset < 0 || !ri.src) continue;
        size_t pi = corner * (size_t)stride + (size_t)ri.pOffset;
        if (pi >= p.size()) continue;
        int vi = p[pi];
        if (vi < 0) continue;
        const DaeSource& s = *ri.src;
        size_t base = (size_t)vi * (size_t)s.stride +
                      (size_t)ri.vOffset + (size_t)s.offset;
        if (ri.semantic == "position") {
            if (base + 2 < s.data.size()) {
                c.pos = Vec3(s.data[base], s.data[base+1], s.data[base+2]);
                c.hasPos = true;
            }
        } else if (ri.semantic == "normal") {
            if (base + 2 < s.data.size()) {
                c.nor = Vec3(s.data[base], s.data[base+1], s.data[base+2]);
                c.hasNor = true;
            }
        } else if (ri.semantic == "texcoord") {
            if (ri.set != uvSet || base + 1 >= s.data.size()) continue;
            c.uv = Vec2(s.data[base], s.data[base+1]);
            c.hasUV = true;
        } else if (ri.semantic == "color") {
            if (ri.set != colorSet || base + 2 >= s.data.size()) continue;
            c.col = Vec3(s.data[base], s.data[base+1], s.data[base+2]);
            c.hasCol = true;
        }
    }
    return c;
}

static void appendTriangle(Mesh& out, const Corner& a, const Corner& b, const Corner& c,
                           const Mat4& world, const Vec3& defaultColor,
                           bool& allHaveNormal) {
    const Corner* cs[3] = { &a, &b, &c };
    uint32_t base = (uint32_t)out.pos.size();
    for (int i = 0; i < 3; ++i) {
        const Corner& q = *cs[i];
        out.pos.push_back(applyPoint(world, q.pos));
        if (q.hasNor) out.nor.push_back(normalize(applyDir(world, q.nor)));
        else { out.nor.push_back(Vec3(0, 0, 0)); allHaveNormal = false; }
        out.uv.push_back(q.hasUV ? q.uv : Vec2(0, 0));
        out.col.push_back(q.hasCol ? q.col : defaultColor);
        out.idx.push_back(base + (uint32_t)i);
    }
}

// 单个多边形角点组：先三角化，再按角点输出独立顶点。
static void appendPolygon(const std::vector<Corner>& cs, const Mat4& world,
                          const Vec3& defaultColor, bool& allHaveNormal, Mesh& out) {
    if (cs.size() < 3) return;
    std::vector<Vec3> pts;
    pts.reserve(cs.size());
    for (size_t i = 0; i < cs.size(); ++i) pts.push_back(cs[i].pos);
    std::vector<int> tri;
    ext::triangulatePolygon(pts, tri);
    for (size_t k = 0; k + 2 < tri.size(); k += 3) {
        int ia = tri[k], ib = tri[k+1], ic = tri[k+2];
        if (ia < 0 || ib < 0 || ic < 0 ||
            (size_t)ia >= cs.size() || (size_t)ib >= cs.size() || (size_t)ic >= cs.size())
            continue;
        if (ia == ib || ib == ic || ia == ic) continue;
        if (!cs[ia].hasPos || !cs[ib].hasPos || !cs[ic].hasPos) continue;
        appendTriangle(out, cs[ia], cs[ib], cs[ic], world, defaultColor, allHaveNormal);
    }
}

static bool parsePrimitive(const ext::XmlNode& prim, const std::string& type,
                           const std::map<std::string, DaeSource>& sources,
                           const std::map<std::string, DaeVertices>& vertices,
                           const Mat4& world, const Vec3& defaultColor,
                           Mesh& out, bool& allHaveNormal) {
    std::vector<DaeInput> pins;
    for (size_t i = 0; i < prim.children.size(); ++i)
        if (prim.children[i].name == "input")
            pins.push_back(readInput(prim.children[i]));
    std::vector<ResolvedInput> inputs;
    resolveInputs(pins, sources, vertices, inputs);
    if (inputs.empty()) return false;

    int stride = 0;
    int uvSet = -1, colorSet = -1;
    for (size_t i = 0; i < inputs.size(); ++i) {
        stride = std::max(stride, inputs[i].pOffset + 1);
        if (inputs[i].semantic == "texcoord" && (uvSet < 0 || inputs[i].set < uvSet))
            uvSet = inputs[i].set;
        if (inputs[i].semantic == "color" && (colorSet < 0 || inputs[i].set < colorSet))
            colorSet = inputs[i].set;
    }
    if (stride <= 0) return false;

    // 三角化按最小 set 通道取 UV / 颜色（通常 set=0）。
    std::vector<ResolvedInput> filtered;
    for (size_t i = 0; i < inputs.size(); ++i) {
        const ResolvedInput& ri = inputs[i];
        if (ri.semantic == "texcoord" && ri.set != uvSet) continue;
        if (ri.semantic == "color" && ri.set != colorSet) continue;
        filtered.push_back(ri);
    }

    if (type == "triangles") {
        const ext::XmlNode* pn = prim.find("p");
        if (!pn) return false;
        std::vector<int> p = parseInts(ext::nodeText(pn));
        size_t nc = p.size() / (size_t)stride;
        if (nc < 3) return false;
        for (size_t t = 0; t + 2 < nc; t += 3) {
            Corner a = readCorner(p, t,     stride, filtered, uvSet, colorSet);
            Corner b = readCorner(p, t + 1, stride, filtered, uvSet, colorSet);
            Corner c = readCorner(p, t + 2, stride, filtered, uvSet, colorSet);
            if (!a.hasPos || !b.hasPos || !c.hasPos) continue;
            appendTriangle(out, a, b, c, world, defaultColor, allHaveNormal);
        }
        return true;
    }

    if (type == "polylist") {
        const ext::XmlNode* vc = prim.find("vcount");
        const ext::XmlNode* pn = prim.find("p");
        if (!vc || !pn) return false;
        std::vector<int> vcounts = parseInts(ext::nodeText(vc));
        std::vector<int> p = parseInts(ext::nodeText(pn));
        size_t totalCorners = p.size() / (size_t)stride;
        size_t off = 0;
        for (size_t poly = 0; poly < vcounts.size(); ++poly) {
            int n = vcounts[poly];
            if (n < 3) { if (n > 0) off += (size_t)n; continue; }
            if (off + (size_t)n > totalCorners) break;
            std::vector<Corner> cs;
            cs.reserve((size_t)n);
            for (int j = 0; j < n; ++j)
                cs.push_back(readCorner(p, off + (size_t)j, stride, filtered, uvSet, colorSet));
            off += (size_t)n;
            appendPolygon(cs, world, defaultColor, allHaveNormal, out);
        }
        return true;
    }

    if (type == "polygons") {
        std::vector<const ext::XmlNode*> ps;
        directChildren(prim, "p", ps);
        for (size_t i = 0; i < ps.size(); ++i) {
            std::vector<int> p = parseInts(ext::nodeText(ps[i]));
            size_t nc = p.size() / (size_t)stride;
            if (nc < 3) continue;
            std::vector<Corner> cs;
            cs.reserve(nc);
            for (size_t j = 0; j < nc; ++j)
                cs.push_back(readCorner(p, j, stride, filtered, uvSet, colorSet));
            appendPolygon(cs, world, defaultColor, allHaveNormal, out);
        }
        return true;
    }

    return false;
}

static void processGeometry(const ext::XmlNode& geom, const Mat4& world,
                            const Vec3& color, DaeContext& ctx) {
    const ext::XmlNode* mesh = geom.find("mesh");
    if (!mesh) return;
    std::map<std::string, DaeSource> sources;
    collectSources(*mesh, sources);
    std::map<std::string, DaeVertices> vertices;
    collectVertices(*mesh, vertices);

    static const char* types[] = { "triangles", "polylist", "polygons" };
    for (size_t t = 0; t < sizeof(types)/sizeof(types[0]); ++t) {
        std::vector<const ext::XmlNode*> prims;
        directChildren(*mesh, types[t], prims);
        for (size_t i = 0; i < prims.size(); ++i)
            parsePrimitive(*prims[i], types[t], sources, vertices,
                           world, color, *ctx.out, ctx.allHaveNormal);
    }

    // 记录不支持的 primitive 类型，供最终报错提示。
    static const char* unsupported[] =
        { "lines", "linestrips", "trifans", "tristrips", "splines" };
    for (size_t i = 0; i < sizeof(unsupported)/sizeof(unsupported[0]); ++i) {
        std::vector<const ext::XmlNode*> found;
        directChildren(*mesh, unsupported[i], found);
        if (!found.empty()) ctx.unsupported.push_back(unsupported[i]);
    }
}

// ---------- 场景节点 ----------
static void processInstance(const ext::XmlNode& inst, const Mat4& world, DaeContext& ctx) {
    std::string gid = stripHash(inst.attrOr("url"));
    std::map<std::string, const ext::XmlNode*>::const_iterator git = ctx.geometries.find(gid);
    if (git == ctx.geometries.end()) return;

    Vec3 color(1, 1, 1);
    std::string relTex;
    std::vector<const ext::XmlNode*> ims;
    inst.collect("instance_material", ims);
    if (!ims.empty()) {
        std::string mid = stripHash(ims[0]->attrOr("target"));
        std::map<std::string, std::string>::const_iterator mit = ctx.materialEffect.find(mid);
        if (mit != ctx.materialEffect.end()) {
            std::map<std::string, Vec3>::const_iterator cit = ctx.effectColor.find(mit->second);
            if (cit != ctx.effectColor.end()) color = cit->second;
            std::map<std::string, std::string>::const_iterator tit = ctx.effectTexPath.find(mit->second);
            if (tit != ctx.effectTexPath.end()) relTex = tit->second;
        }
    }
    if (!relTex.empty() && ctx.firstTexPath.empty())
        ctx.firstTexPath = makeAbsolute(ctx.daeDir, relTex);

    processGeometry(*git->second, world, color, ctx);
}

static void walkNodes(const ext::XmlNode& node, const Mat4& parent, DaeContext& ctx, int depth) {
    if (depth > 32) return;
    Mat4 world = parent * nodeLocal(node);
    std::vector<const ext::XmlNode*> igs;
    directChildren(node, "instance_geometry", igs);
    for (size_t i = 0; i < igs.size(); ++i) processInstance(*igs[i], world, ctx);
    std::vector<const ext::XmlNode*> kids;
    directChildren(node, "node", kids);
    for (size_t i = 0; i < kids.size(); ++i) walkNodes(*kids[i], world, ctx, depth + 1);
}

} // namespace

// assimp 在根节点施加 <unit meter> 缩放并把 X/Z_UP 转成 Y_UP（本项目为 Y-up）。
static void applyAssetTransform(const ext::XmlNode& collada, Mesh& out) {
    double scale=1.0;
    int up=1;
    std::vector<const ext::XmlNode*> assets;
    directChildren(collada,"asset",assets);
    for (size_t i=0;i<assets.size();++i) {
        std::vector<const ext::XmlNode*> units;
        directChildren(*assets[i],"unit",units);
        if (!units.empty()) {
            const char* m=units[0]->attrOr("meter").c_str();
            if (m && *m) {
                double v=std::strtod(m,0);
                if (std::isfinite(v) && v>1e-9) scale=v;
            }
        }
        std::vector<const ext::XmlNode*> ups;
        directChildren(*assets[i],"up_axis",ups);
        if (!ups.empty()) {
            std::string u=ext::lower(nodeText(ups[0]));
            if (u.find("z_up")!=std::string::npos) up=2;
            else if (u.find("x_up")!=std::string::npos) up=0;
        }
    }
    if (std::fabs(scale-1.0)<1e-9 && up==1) return;
    for (size_t i=0;i<out.pos.size();++i) {
        Vec3 p=out.pos[i];
        if (up==2) p=Vec3(p.x,p.z,-p.y);
        else if (up==0) p=Vec3(-p.y,p.x,p.z);
        out.pos[i]=p*(float)scale;
        if (i<out.nor.size()) {
            Vec3 n=out.nor[i];
            if (up==2) n=Vec3(n.x,n.z,-n.y);
            else if (up==0) n=Vec3(-n.y,n.x,n.z);
            out.nor[i]=n;
        }
    }
}

bool loadDAE(const std::string& path, Mesh& out, std::string* err) {
    out.clear();
    std::ifstream f = openMeshFile(path, std::ios::binary);
    if (!f) { if (err) *err = "无法打开 DAE 文件: " + path; return false; }
    std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (content.empty()) { if (err) *err = "DAE 文件为空: " + path; return false; }

    ext::XmlNode root;
    std::string xerr;
    if (!ext::parseXML(content, root, &xerr)) {
        if (err) *err = "DAE XML 解析失败: " + xerr;
        return false;
    }
    const ext::XmlNode* collada = root.find("COLLADA");
    if (!collada) { if (err) *err = "DAE 根节点不是 COLLADA"; return false; }

    DaeContext ctx;
    ctx.daeDir = dirName(path);
    ctx.out = &out;
    parseMaterials(*collada, ctx);

    std::vector<const ext::XmlNode*> libs;
    directChildren(*collada, "library_geometries", libs);
    for (size_t i = 0; i < libs.size(); ++i) {
        std::vector<const ext::XmlNode*> gs;
        directChildren(*libs[i], "geometry", gs);
        for (size_t j = 0; j < gs.size(); ++j) {
            std::string id = gs[j]->attrOr("id");
            if (!id.empty() && !ctx.geometries.count(id)) ctx.geometries[id] = gs[j];
        }
    }

    libs.clear();
    directChildren(*collada, "library_visual_scenes", libs);
    for (size_t i = 0; i < libs.size(); ++i) {
        std::vector<const ext::XmlNode*> scenes;
        directChildren(*libs[i], "visual_scene", scenes);
        for (size_t j = 0; j < scenes.size(); ++j) {
            std::vector<const ext::XmlNode*> nodes;
            directChildren(*scenes[j], "node", nodes);
            for (size_t k = 0; k < nodes.size(); ++k)
                walkNodes(*nodes[k], Mat4(), ctx, 0);
        }
    }

    // 少数导出器只写 library_geometries 而没有 visual_scene 实例：
    // 此时用单位矩阵解析所有几何体，避免把可解析的网格误判为失败。
    if (out.idx.empty() && !ctx.geometries.empty()) {
        for (std::map<std::string, const ext::XmlNode*>::const_iterator it = ctx.geometries.begin();
             it != ctx.geometries.end(); ++it)
            processGeometry(*it->second, Mat4(), Vec3(1, 1, 1), ctx);
    }

    if (out.idx.empty()) {
        std::string hint;
        if (!ctx.unsupported.empty()) {
            hint = "（不支持的 primitive 类型: ";
            for (size_t i = 0; i < ctx.unsupported.size(); ++i) {
                if (i) hint += ", ";
                hint += ctx.unsupported[i];
            }
            hint += "）";
        } else {
            hint = "（未找到 <triangles>/<polylist>/<polygons> 或 <instance_geometry>）";
        }
        if (err) *err = "DAE 中未找到可解析的三角面" + hint;
        return false;
    }

    if (!ctx.allHaveNormal) out.computeNormals();
    applyAssetTransform(*collada, out);

    if (!ctx.firstTexPath.empty()) {
        MeshTexture tex;
        std::string terr;
        if (loadTextureFile(ctx.firstTexPath, true, tex, &terr))
            applyTextureToMesh(out, tex);
    }
    if (out.name.empty()) out.name = path;
    return true;
}
