#pragma once
#include "mesh.h"
#include <vector>
#include <string>

struct MountHole {
    float x, z;   // 板子局部坐标（相对板中心），单位 mm
    float d;      // 孔径（直径，mm）；<=0 时回退全局 post_hole_r
};

struct Cutout {
    int face;     // 0=front(+z) 1=back(-z) 2=left(-x) 3=right(+x)
    float u;      // 沿墙面水平方向的中心位置
    float w;      // 开孔宽度
    float y0;     // 开孔下沿距盒底高度
    float h;      // 开孔高度
};

// 平板开孔（笔记本外壳面的矩形开口）
struct Slot {
    float x, z;   // 相对板中心的局部坐标
    float w, d;   // 孔宽(X) / 孔深(Z)
};

// 2D 轮廓（闭合多边形）：矩形、圆、椭圆、任意多边形开孔统一表示。
// 侧壁轮廓的坐标为 (u, 高度)，平板轮廓的坐标为 (x, z)。
// 约定：轮廓为凸多边形（或竖直线截面只有一个区间的简单多边形）。
struct Profile {
    std::vector<std::pair<float,float>> pts;
};
struct WallOpening {
    int face;
    Profile profile;
};

// 连接器开口：按型号表生成标准尺寸（见 connectors.h）
struct ConnectorSpec {
    std::string name;
    int face;    // 0=front(+z) 1=back(-z) 2=left(-x) 3=right(+x)
    float u;     // 沿墙面水平中心
    float v;     // 开口中心距盒底高度
};

struct CaseConfig {
    // 形状预设: box(默认) / sphere / ellipsoid / keycap / plate
    std::string shape = "box";

    // 渲染颜色（0..1）：外壳 / PCB 板 / 元件占位盒 / 导入模型(无自带颜色时) / 网格
    Vec3 caseColor    = Vec3(0.68f, 0.72f, 0.78f);
    Vec3 boardColor   = Vec3(0.12f, 0.48f, 0.24f);
    Vec3 keepoutColor = Vec3(0.95f, 0.65f, 0.15f);
    Vec3 modelColor   = Vec3(0.35f, 0.72f, 0.92f);
    Vec3 gridColor    = Vec3(0.30f, 0.30f, 0.32f);

    // 板子
    float boardW = 50.0f;
    float boardD = 30.0f;
    float boardT = 1.6f;
    float componentH = 15.0f;   // 最高元件距板顶的高度
    float clearance = 0.8f;     // 板边到内壁的间隙
    // 外壳
    float wall = 2.0f;
    float floor = 2.0f;
    float lid = 2.0f;
    bool lidEnabled = true;
    bool postsEnabled = true;
    float postR = 3.0f;         // 安装柱外半径
    float postHoleR = 1.0f;     // 安装柱中心螺丝孔半径
    // 列表
    std::vector<MountHole> holes;
    std::vector<Cutout> cutouts;
    std::vector<ConnectorSpec> connectors;   // connector = 型号, 面, u, v
    float connectorTol = 0.2f;               // 连接器开口单边装配余量
    bool exportOriginalCoords = false;       // 导出导入模型时保留原始坐标（不居中/贴地/并排）

    // ---- 形状参数（仅对应 shape 时使用）----
    float radius = 15.0f;   // sphere
    float radiusX = 20.0f, radiusY = 12.0f, radiusZ = 20.0f;  // ellipsoid
    int   segments = 24;    // sphere / ellipsoid
    float baseW = 18.0f, baseD = 18.0f;   // keycap 下底
    float topScale = 0.72f;               // keycap 上底收缩比
    float keyH = 8.0f;                    // keycap 高度
    float plateW = 340.0f, plateD = 240.0f, plateT = 2.0f;  // plate
    std::vector<Slot> slots;              // plate 开孔（旧式矩形，解析后并入 plateOpenings）

    // 统一的开孔轮廓（矩形 cutout / slot 解析后也会转成 Profile）
    std::vector<WallOpening> wallOpenings;
    std::vector<Profile>     plateOpenings;
};

bool loadConfig(const std::string& path, CaseConfig& cfg, std::string* err);
// 分件生成：base = 底板 + 四面墙 + 安装柱（或非 box 形状的完整几何），lid = 顶盖
void buildCaseParts(const CaseConfig& cfg, Mesh& base, Mesh& lid);
// 生成外壳（base + lid 合并），保持原有调用方式
void buildCase(const CaseConfig& cfg, Mesh& out);
// 生成板子本体（参考用，绿色）
void buildBoard(const CaseConfig& cfg, Mesh& out);
// 生成元件占位盒（线框显示用）
void buildComponentBox(const CaseConfig& cfg, Mesh& out);
