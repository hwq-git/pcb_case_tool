// vdb_io.cpp — OpenVDB 二进制 .vdb 只读加载器
//
// 仅支持 FloatGrid / DoubleGrid / BoolGrid 的「体素表面」（体素直接展开为立方体外表面，
// 不做 marching cubes）。实现依据 OpenVDB 5.x~8.x 常见的二进制布局；对存在版本歧义的
// 字段采用多种变体试探 + 严格一致性校验，任何校验不通过都返回中文错误，绝不输出
// 未经验证的几何。
//
// 不支持：多 grid 合并（只取第一个体素 grid）、root / internal tile 展开、blosc、
// half 值、vector grid、非标量 transform（旋转/shear 会被忽略非对角项）。
#include "ext_formats.h"
#include "ext_common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

namespace {

// 两种写法都要接受：
//   0x56444220 = "VDB " 按大端读法（小端写出时文件字节为 " BDV"）
//   0x20424456 = 裸 ASCII "VDB " 按小端读法（真实 OpenVDB 常见写法）
// FILE magic 同理。
const uint32_t OPENVDB_MAGIC    = 0x56444220u;
const uint32_t OPENVDB_MAGIC_LE = 0x20424456u;
const uint32_t FILE_MAGIC       = 0x46494c45u;
const uint32_t FILE_MAGIC_LE    = 0x454c4946u;
const size_t   MAX_VOXELS       = 50000;
const size_t   MAX_GRIDS        = 1024;
const size_t   MAX_META         = 2048;

static uint32_t rd32at(const std::vector<unsigned char>& b, size_t p) {
    return (uint32_t)b[p] | ((uint32_t)b[p+1] << 8) |
           ((uint32_t)b[p+2] << 16) | ((uint32_t)b[p+3] << 24);
}

// 同时接受大端常量、小端常量与裸 ASCII 字节三种表示。
static bool magicIs(const std::vector<unsigned char>& b, size_t p,
                    uint32_t beValue, uint32_t leValue, const char* ascii) {
    if (p + 4 > b.size()) return false;
    uint32_t v = rd32at(b, p);
    if (v == beValue || v == leValue) return true;
    return b[p] == (unsigned char)ascii[0] && b[p+1] == (unsigned char)ascii[1] &&
           b[p+2] == (unsigned char)ascii[2] && b[p+3] == (unsigned char)ascii[3];
}

// ---------------- 带边界检查的小端读取器 ----------------
struct Reader {
    const std::vector<unsigned char>& b;
    size_t pos;
    bool valid;
    std::string err;

    explicit Reader(const std::vector<unsigned char>& bytes, size_t start = 0)
        : b(bytes), pos(start), valid(true) {}

    void fail(const std::string& msg) {
        if (valid) { valid = false; err = msg; }
    }
    bool need(size_t n) {
        if (!valid) return false;
        if (n > b.size() || pos > b.size() - n) {
            fail("VDB 文件数据截断或偏移越界");
            return false;
        }
        return true;
    }
    uint8_t u8() {
        if (!need(1)) return 0;
        return b[pos++];
    }
    uint16_t u16() {
        if (!need(2)) return 0;
        uint16_t v = (uint16_t)b[pos] | ((uint16_t)b[pos+1] << 8);
        pos += 2; return v;
    }
    uint32_t u32() {
        if (!need(4)) return 0;
        uint32_t v = rd32at(b, pos);
        pos += 4; return v;
    }
    int32_t i32() { return (int32_t)u32(); }
    uint64_t u64() {
        if (!need(8)) return 0;
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= ((uint64_t)b[pos + (size_t)i]) << (8 * i);
        pos += 8; return v;
    }
    float f32() {
        uint32_t bits = u32();
        float v; std::memcpy(&v, &bits, 4); return v;
    }
    double f64() {
        if (!need(8)) return 0.0;
        double v; std::memcpy(&v, &b[pos], 8); pos += 8; return v;
    }
    void skip(size_t n) {
        if (!need(n)) return;
        pos += n;
    }
    std::string cstr(size_t maxLen = 4096) {
        if (!valid) return std::string();
        size_t p = pos;
        while (p < b.size() && b[p] != 0) {
            if (p - pos >= maxLen) { fail("VDB 字符串过长（文件损坏）"); return std::string(); }
            ++p;
        }
        if (p >= b.size()) { fail("VDB 字符串缺少 null 结尾"); return std::string(); }
        std::string s(reinterpret_cast<const char*>(&b[pos]), p - pos);
        pos = p + 1;
        return s;
    }
};

static void setErr(std::string* err, const std::string& msg) {
    if (err) *err = msg;
}

// ---------------- 文件头 ----------------
static bool parseHeader(Reader& r, uint64_t& dataOff, uint64_t& gridIndexOff) {
    if (!r.need(4)) return false;
    if (!magicIs(r.b, 0, OPENVDB_MAGIC, OPENVDB_MAGIC_LE, "VDB ")) {
        r.fail("不是 OpenVDB 文件（文件头 magic 应为 \"VDB \" / 0x56444220 / 0x20424456）");
        return false;
    }
    r.pos = 4;
    uint16_t major = r.u16();
    uint16_t minor = r.u16();
    uint32_t libVer = r.u32();
    (void)minor; (void)libVer;
    if (!r.valid) return false;
    if (major < 1 || major > 12) {
        r.fail("VDB 文件头主版本号异常: " + std::to_string((int)major));
        return false;
    }

    // 版本串：标准布局为 32 字节定长 null 结尾 char[]；为兼容变体，从库版本字段之后
    // 起在有限窗口内搜索 "FILE" magic，并要求其前 1 字节为 null。
    size_t searchStart = r.pos; // 12
    size_t searchEnd = std::min(r.b.size(), searchStart + 64);
    size_t fmPos = std::string::npos;
    for (size_t p = searchStart; p + 4 <= searchEnd; ++p) {
        if (magicIs(r.b, p, FILE_MAGIC, FILE_MAGIC_LE, "FILE")) { fmPos = p; break; }
    }
    if (fmPos == std::string::npos) { r.fail("VDB 文件头缺少 FILE magic"); return false; }
    if (fmPos == searchStart || r.b[fmPos-1] != 0) {
        r.fail("VDB 版本字符串格式异常（非 null 结尾）");
        return false;
    }
    r.pos = fmPos + 4;

    uint64_t headerOff = r.u64(); // 本文件头在文件中的偏移（通常为 0）
    uint64_t dOff      = r.u64(); // 数据段起始
    uint64_t giOff     = r.u64(); // grid index 起始
    (void)headerOff;
    if (!r.valid) return false;
    if (dOff == 0 || giOff == 0) { r.fail("VDB 文件头中的段偏移为 0（文件不完整）"); return false; }
    if (dOff < 72 || giOff < dOff || giOff > r.b.size()) {
        r.fail("VDB 文件头中的段偏移越界或顺序不合理");
        return false;
    }
    dataOff = dOff;
    gridIndexOff = giOff;
    return true;
}

// ---------------- Grid Index ----------------
struct GridDesc {
    std::string name;
    std::string type;
    std::string compressor; // 已转小写
    uint64_t dataOffset;
    uint64_t blockCount;
    double transform[16];
    GridDesc(): dataOffset(0), blockCount(0) {
        for (int i = 0; i < 16; ++i) transform[i] = 0.0;
    }
};

// 跳过一段元数据值；未知类型返回 false（变体失败），不猜测长度。
static bool skipMetaValue(Reader& r, const std::string& t, bool boolAs4) {
    if (t == "bool")          r.skip(boolAs4 ? 4 : 1);
    else if (t == "int32" || t == "uint32" || t == "float") r.skip(4);
    else if (t == "int64" || t == "uint64" || t == "double") r.skip(8);
    else if (t == "vec3i" || t == "vec3f") r.skip(12);
    else if (t == "vec3d") r.skip(24);
    else if (t == "mat4d") r.skip(128);
    else if (t == "string") r.cstr();
    else return false; // 未知类型：此变体不成立
    return r.valid;
}

// 尝试用给定变体解析一个 grid descriptor；成功时 endPos 为描述符结束位置。
static bool parseDescOnce(const std::vector<unsigned char>& b, size_t start,
                          bool boolAs4, bool hasMapType, GridDesc& gd, size_t& endPos) {
    Reader r(b, start + 4); // 跳过 size 字段
    gd.name       = r.cstr();
    gd.type       = r.cstr();
    gd.compressor = ext::lower(r.cstr());
    if (!r.valid) return false;
    if (gd.compressor.empty()) gd.compressor = "none";

    for (size_t i = 0; i < MAX_META; ++i) {
        std::string n = r.cstr();
        if (!r.valid) return false;
        if (n.empty()) break; // 空名 = 元数据结束
        std::string t = r.cstr();
        if (!r.valid) return false;
        if (!skipMetaValue(r, t, boolAs4)) return false;
    }
    if (!r.valid) return false;

    r.u32(); // gridID
    if (hasMapType) r.u32(); // map type（部分版本写入）
    for (int i = 0; i < 16; ++i) gd.transform[i] = r.f64();
    gd.dataOffset = r.u64();
    gd.blockCount = r.u64();
    r.u64(); // aux
    if (!r.valid) return false;
    endPos = r.pos;
    return true;
}

static bool parseGridIndex(const std::vector<unsigned char>& b, uint64_t gridIndexOff,
                           std::vector<GridDesc>& grids, std::string* err) {
    size_t p = (size_t)gridIndexOff;
    for (size_t k = 0; k < MAX_GRIDS; ++k) {
        if (p >= b.size()) break;
        if (p + 4 > b.size()) { setErr(err, "VDB grid index 在文件尾截断"); return false; }
        uint32_t sz = rd32at(b, p);
        if (sz == 0) break; // 结束标记
        if (sz > b.size() - p) { setErr(err, "VDB grid descriptor 长度越界"); return false; }
        if (sz < 40) { setErr(err, "VDB grid descriptor 长度过小"); return false; }

        bool ok = false;
        size_t endPos = 0;
        GridDesc gd;
        // 两种常见歧义：bool 元数据值 1/4 字节、transform 前有无 int32 mapType。
        // 仅靠 size 对齐不足以区分（ size 含/不含自身会与 mapType 的 4 字节互相抵消），
        // 因此还要求解析出的 dataOffset / blockCount 合理，避免把错位变体当成正确结果。
        for (int ba = 0; ba < 2 && !ok; ++ba) {
            for (int mt = 0; mt < 2 && !ok; ++mt) {
                GridDesc cand; size_t ep = 0;
                if (parseDescOnce(b, p, ba == 1, mt == 1, cand, ep)) {
                    bool sizeOk = (ep == p + (size_t)sz) || (ep == p + (size_t)sz + 4);
                    bool sane = cand.dataOffset > 0 && cand.dataOffset < b.size() &&
                                cand.blockCount < 20000000ull;
                    if (sizeOk && sane) { gd = cand; endPos = ep; ok = true; }
                }
            }
        }
        if (!ok) {
            setErr(err, "VDB grid descriptor 解析失败（元数据/变换布局与已知版本不符）");
            return false;
        }
        if (gd.dataOffset == 0 || gd.dataOffset >= b.size()) {
            setErr(err, "VDB grid 数据偏移越界");
            return false;
        }
        grids.push_back(gd);
        p = endPos;
    }
    if (grids.empty()) { setErr(err, "VDB grid index 中没有 grid"); return false; }
    return true;
}

// ---------------- Tree / Leaf ----------------
struct Coord3 {
    int x, y, z;
    Coord3(int a = 0, int b = 0, int c = 0): x(a), y(b), z(c) {}
    bool operator<(const Coord3& o) const {
        if (x != o.x) return x < o.x;
        if (y != o.y) return y < o.y;
        return z < o.z;
    }
};

struct LeafHit {
    int x, y, z;
    std::vector<unsigned char> data; // 解压后的 mask + values
};

// 在 [dataOff, regionEnd) 内按 leaf 的强特征扫描 leaf 节点。
// leaf（局部坐标，index space）：
//   int32 origin[3]（均为 8 的倍数）
//   [uint8 flags]（部分版本有）
//   uint32 compressedSize
//   [uint32 decompressedSize，仅压缩时]
//   compressedSize 字节 buffer；解压后 = 64 字节 active mask + 512*valueSize 字节值
static bool scanLeaves(const std::vector<unsigned char>& b, size_t dataOff,
                       size_t regionEnd, size_t rawSize, bool compressed,
                       size_t expectedCount, std::vector<LeafHit>& hits,
                       std::string* err) {
    size_t p = dataOff;
    while (p < regionEnd && hits.size() < expectedCount) {
        bool found = false;
        if (p + 16 <= regionEnd) {
            int32_t ox = (int32_t)rd32at(b, p);
            int32_t oy = (int32_t)rd32at(b, p + 4);
            int32_t oz = (int32_t)rd32at(b, p + 8);
            // leaf origin 必为 8 的倍数；排除明显垃圾。
            if ((ox & 7) == 0 && (oy & 7) == 0 && (oz & 7) == 0) {
                // 变体 A：有 flags 字节
                // 变体 B：无 flags 字节
                for (int variant = 0; variant < 2 && !found; ++variant) {
                    size_t q = p + 12;
                    if (variant == 0) {
                        // 变体 A：+12 处有 flags 字节，size 在 +13
                        if (q >= regionEnd || b[q] > 1) continue;
                        ++q; // 跳过 flags
                    }
                    // 变体 B：无 flags，size 直接在 +12
                    if (q + 4 > regionEnd) continue;
                    uint32_t csize = rd32at(b, q);
                    q += 4;
                    size_t bufPos = q;
                    if (compressed) {
                        if (q + 4 > regionEnd) continue;
                        uint32_t dsize = rd32at(b, q);
                        q += 4; bufPos = q;
                        if (dsize != rawSize || csize == 0 || csize > regionEnd - q) continue;
                    } else {
                        if (csize != rawSize || csize > regionEnd - q) continue;
                    }
                    std::vector<unsigned char> raw;
                    if (compressed) {
                        const unsigned char* src = &b[bufPos];
                        if (!ext::inflateData(src, csize, raw, false, 0)) {
                            // 兼容使用 raw deflate 的写入方
                            if (!ext::inflateData(src, csize, raw, true, 0)) continue;
                        }
                        if (raw.size() != rawSize) continue;
                    } else {
                        raw.assign(&b[bufPos], &b[bufPos] + rawSize);
                    }
                    LeafHit hit; hit.x = ox; hit.y = oy; hit.z = oz; hit.data = raw;
                    hits.push_back(hit);
                    p = bufPos + (compressed ? (size_t)csize : rawSize);
                    found = true;
                }
            }
        }
        if (!found) ++p;
    }
    if (hits.size() != expectedCount) {
        setErr(err, "VDB leaf 节点数量与 blockCount 不符（解析出 "
                    + std::to_string(hits.size()) + " 个，期望 "
                    + std::to_string(expectedCount) + " 个；可能是不支持的布局或压缩方式）");
        return false;
    }
    return true;
}

// ---------------- 体素 → 表面 ----------------
static void addQuad(Mesh& m, const Vec3 p[4], const Vec3& n) {
    size_t base = m.pos.size();
    for (int i = 0; i < 4; ++i) { m.pos.push_back(p[i]); m.nor.push_back(n); }
    m.idx.push_back((uint32_t)base);     m.idx.push_back((uint32_t)base+1);
    m.idx.push_back((uint32_t)base+2);
    m.idx.push_back((uint32_t)base);     m.idx.push_back((uint32_t)base+2);
    m.idx.push_back((uint32_t)base+3);
}

static bool buildSurface(const std::set<Coord3>& voxels,
                         double sx, double sy, double sz,
                         double tx, double ty, double tz, Mesh& out,
                         std::string* err) {
    // 面定义：+X/-X/+Y/-Y/+Z/-Z，顶点为体素局部 0/1 偏移（逆时针朝外）
    static const int FACE[6][4][3] = {
        {{1,0,0},{1,1,0},{1,1,1},{1,0,1}},
        {{0,0,1},{0,1,1},{0,1,0},{0,0,0}},
        {{0,1,1},{1,1,1},{1,1,0},{0,1,0}},
        {{0,0,0},{1,0,0},{1,0,1},{0,0,1}},
        {{0,0,1},{1,0,1},{1,1,1},{0,1,1}},
        {{0,1,0},{1,1,0},{1,0,0},{0,0,0}}
    };
    static const int NEI[6][3] = {
        {1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}
    };
    static const int OUTV[6][3] = {
        {1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}
    };

    out.clear();
    size_t faces = 0;
    for (std::set<Coord3>::const_iterator it = voxels.begin(); it != voxels.end(); ++it) {
        const Coord3& c = *it;
        for (int f = 0; f < 6; ++f) {
            Coord3 nb(c.x + NEI[f][0], c.y + NEI[f][1], c.z + NEI[f][2]);
            if (voxels.find(nb) != voxels.end()) continue; // 内部面跳过

            Vec3 p[4];
            for (int v = 0; v < 4; ++v) {
                double a = (double)c.x + FACE[f][v][0];
                double bb = (double)c.y + FACE[f][v][1];
                double cc = (double)c.z + FACE[f][v][2];
                p[v] = Vec3((float)(tx + sx * a), (float)(ty + sy * bb), (float)(tz + sz * cc));
            }
            Vec3 outDir((float)(sx * OUTV[f][0]), (float)(sy * OUTV[f][1]), (float)(sz * OUTV[f][2]));
            Vec3 geo = cross(p[1] - p[0], p[2] - p[0]);
            if (dot(geo, outDir) < 0.0f) {
                std::swap(p[1], p[3]); // 翻转绕序，保证外法线
            }
            Vec3 n = normalize(outDir);
            addQuad(out, p, n);
            ++faces;
        }
    }
    if (faces == 0) { setErr(err, "VDB 中没有可输出的体素外表面"); return false; }
    return true;
}

} // namespace

bool loadVDB(const std::string& path, Mesh& out, std::string* err) {
    out.clear();
    std::ifstream f = openMeshFile(path, std::ios::binary);
    if (!f) { setErr(err, "无法打开 VDB 文件: " + path); return false; }
    std::vector<unsigned char> b((std::istreambuf_iterator<char>(f)),
                                 std::istreambuf_iterator<char>());
    if (b.size() < 72) { setErr(err, "VDB 文件过小，不是有效的 OpenVDB 二进制文件"); return false; }

    Reader r(b, 0);
    uint64_t dataOff = 0, gridIndexOff = 0;
    if (!parseHeader(r, dataOff, gridIndexOff)) { setErr(err, r.err); return false; }

    std::vector<GridDesc> grids;
    if (!parseGridIndex(b, gridIndexOff, grids, err)) return false;

    // 选择第一个标量体素 grid
    const GridDesc* sel = 0;
    size_t valueBytes = 0; // 512 个体素值的总字节数（用于校验解压后 buffer 大小）
    for (size_t i = 0; i < grids.size(); ++i) {
        std::string t = ext::lower(grids[i].type);
        if (t.size() > 4 && t.substr(t.size() - 4) == "grid") t = t.substr(0, t.size() - 4);
        size_t vb = 0;
        if (t == "float")       vb = 512u * 4u;
        else if (t == "double") vb = 512u * 8u;
        else if (t == "bool")   vb = 64u; // 512 位位压缩
        if (vb == 0) continue; // 跳过 vector / half 等不支持类型
        sel = &grids[i];
        valueBytes = vb;
        break;
    }
    if (!sel) {
        setErr(err, "VDB 中没有 float/double/bool 标量体素 grid（不支持 vector/half 等类型）");
        return false;
    }
    const std::string comp = sel->compressor;
    if (comp == "blosc") {
        setErr(err, "VDB 使用了 blosc 压缩，暂不支持（请用 zlib 或无压缩重新保存）");
        return false;
    }
    if (comp != "none" && comp != "zlib") {
        setErr(err, "VDB 使用了未知的体素压缩方式: " + comp);
        return false;
    }
    const bool compressed = (comp == "zlib");

    // 提取 axis-aligned scale 与平移；非对角项（旋转/剪切）忽略。
    double sx = sel->transform[0], sy = sel->transform[5], sz = sel->transform[10];
    if (!std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(sz) ||
        sx == 0.0 || sy == 0.0 || sz == 0.0) {
        setErr(err, "VDB grid transform 的缩放无效（旋转/剪切或零缩放不受支持）");
        return false;
    }
    double tx = sel->transform[3],  ty = sel->transform[7],  tz = sel->transform[11];
    if (tx == 0.0 && ty == 0.0 && tz == 0.0) {
        // 兼容列主序写法
        tx = sel->transform[12]; ty = sel->transform[13]; tz = sel->transform[14];
    }
    if (!std::isfinite(tx) || !std::isfinite(ty) || !std::isfinite(tz)) {
        setErr(err, "VDB grid transform 的平移无效");
        return false;
    }

    // grid 数据段：[dataOffset, 下一个 grid 数据偏移 或 gridIndexOffset)
    uint64_t regionEnd = gridIndexOff;
    for (size_t i = 0; i < grids.size(); ++i) {
        if (grids[i].dataOffset > sel->dataOffset && grids[i].dataOffset < regionEnd)
            regionEnd = grids[i].dataOffset;
    }
    if (sel->dataOffset + 4 > regionEnd || sel->dataOffset >= b.size()) {
        setErr(err, "VDB grid 数据段无效（偏移越界或为空）");
        return false;
    }
    regionEnd = std::min<uint64_t>(regionEnd, b.size());

    // 树头（depth + 节点计数）布局在版本间不统一，且提取体素并不依赖它：
    // 这里只用 descriptor 的 blockCount + leaf 强特征扫描做一致性校验。
    if (sel->dataOffset + 16 > regionEnd) {
        setErr(err, "VDB grid 数据段过短，无法包含 leaf 节点");
        return false;
    }

    size_t rawSize = 64 + valueBytes; // 64 字节 active mask + 512 个体素值
    uint64_t expected = sel->blockCount;
    if (expected == 0) {
        // 空 grid：合法但无几何
        setErr(err, "VDB grid 不含 leaf 节点（无体素表面）");
        return false;
    }
    if (expected > 20000000) {
        setErr(err, "VDB blockCount 异常过大");
        return false;
    }

    std::vector<LeafHit> hits;
    if (!scanLeaves(b, (size_t)sel->dataOffset, (size_t)regionEnd, rawSize,
                    compressed, (size_t)expected, hits, err)) return false;

    std::set<Coord3> voxels;
    for (size_t i = 0; i < hits.size(); ++i) {
        const LeafHit& h = hits[i];
        const std::vector<unsigned char>& d = h.data;
        for (int idx = 0; idx < 512; ++idx) {
            if (!(d[idx >> 3] & (1u << (idx & 7)))) continue; // active mask
            int lx = idx & 7;
            int ly = (idx >> 3) & 7;
            int lz = (idx >> 6) & 7;
            Coord3 c(h.x + lx, h.y + ly, h.z + lz);
            if (voxels.find(c) != voxels.end()) continue;
            if (voxels.size() >= MAX_VOXELS) {
                setErr(err, "VDB 活跃体素数超过 5 万上限，请先降采样再转换");
                return false;
            }
            voxels.insert(c);
        }
    }
    if (voxels.empty()) { setErr(err, "VDB 中没有 active 体素"); return false; }

    if (!buildSurface(voxels, sx, sy, sz, tx, ty, tz, out, err)) return false;
    out.name = sel->name;
    return true;
}
