#pragma once
#include "mesh.h"
#include <vector>
#include <string>

struct MountHole {
    float x, z;   // 板子局部坐标（相对板中心），单位 mm
    float d;      // 孔径
};

struct Cutout {
    int face;     // 0=front(+z) 1=back(-z) 2=left(-x) 3=right(+x)
    float u;      // 沿墙面水平方向的中心位置
    float w;      // 开孔宽度
    float y0;     // 开孔下沿距盒底高度
    float h;      // 开孔高度
};

struct CaseConfig {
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
};

bool loadConfig(const std::string& path, CaseConfig& cfg, std::string* err);
// 生成外壳（底板 + 四面带孔墙 + 安装柱 + 顶盖）
void buildCase(const CaseConfig& cfg, Mesh& out);
// 生成板子本体（参考用，绿色）
void buildBoard(const CaseConfig& cfg, Mesh& out);
// 生成元件占位盒（线框显示用）
void buildComponentBox(const CaseConfig& cfg, Mesh& out);
