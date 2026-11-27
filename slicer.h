#pragma once
#include "mesh.h"
#include <string>
#include <vector>

// 3D 打印切片：沿本项目的 Y 轴（高度）按层高切开网格。
// 输出两类数据：
//   outlines —— 每层截面轮廓环，用于 3D 视图预览与 SVG/DXF 叠层导出
//   infill   —— 每层填充线段，配合 G-code 导出
// 所有坐标仍用 Vec3，点的 y 固定为该层截面高度；G-code 中把模型 Y 映射为打印机 Z。

struct SliceConfig {
    float layerHeight;      // 层高 mm，默认 0.20
    float lineWidth;        // 挤出线宽 / 喷嘴直径 mm，默认 0.40
    int   shellCount;       // 外壳圈数，默认 2
    float infillDensity;    // 填充密度 0..1，默认 0.20（0=空心，1=实心）
    float infillAngle;      // 填充线角度（度），默认 45
    int   solidLayers;      // 顶/底实心层数，默认 3
    float filamentDiameter; // 耗材直径 mm，默认 1.75
    float printSpeed;       // 打印速度 mm/s，默认 60
    float travelSpeed;      // 空驶速度 mm/s，默认 120
    float hotendTemp;       // 喷头温度，默认 200
    float bedTemp;          // 热床温度，默认 60
    bool  centerXY;         // G-code 中把模型 XY 中心移到 (0,0)，默认 true

    SliceConfig()
        : layerHeight(0.20f), lineWidth(0.40f), shellCount(2),
          infillDensity(0.20f), infillAngle(45.0f), solidLayers(3),
          filamentDiameter(1.75f), printSpeed(60.0f), travelSpeed(120.0f),
          hotendTemp(200.0f), bedTemp(60.0f), centerXY(true) {}
};

struct SlicePath {
    std::vector<Vec3> pts;
    bool closed;
    SlicePath() : closed(false) {}
};

struct SliceLayer {
    int index;
    float y;                       // 截面高度（层中心）
    std::vector<SlicePath> outlines;  // 原始截面环（预览 / SVG / DXF）
    std::vector<SlicePath> shells;    // 向内偏移得到的外壳圈（G-code perimeter）
    std::vector<SlicePath> infill;    // 内部填充线段
    bool solid;                    // 该层是否整体为实心层（首/末 solidLayers 层）
    SliceLayer() : index(0), y(0.0f), solid(false) {}
};

struct SliceResult {
    std::vector<SliceLayer> layers;
    SliceConfig cfg;
    Vec3 lo, hi;
    size_t srcTris;
    SliceResult() : srcTris(0) {}
    size_t layerCount() const { return layers.size(); }
};

// 从 ini 读取 slice_* 参数（键缺失时保留默认值）。文件打不开返回 false。
bool loadSliceConfig(const std::string& path, SliceConfig& cfg, std::string* err = nullptr);

// 对网格切片。失败返回 false 并填 err。
bool sliceMesh(const Mesh& mesh, const SliceConfig& cfg, SliceResult& out, std::string* err = nullptr);

// G-code 文本生成（不写文件，便于自检与预览）。模型 Y → 打印机 Z，X/Z → 打印机 X/Y。
std::string buildGCode(const SliceResult& slices);
bool saveGCode(const std::string& path, const SliceResult& slices, std::string* err = nullptr);

// 叠层轮廓导出：SVG 为单文件多图层（每层一个 <g>）；DXF 为 AC1015 LWPOLYLINE 图层。
// 这两项为尽力实现，失败返回 false 并填 err，不影响 G-code 主流程。
bool saveSliceSVG(const std::string& path, const SliceResult& slices, std::string* err = nullptr);
bool saveSliceDXF(const std::string& path, const SliceResult& slices, std::string* err = nullptr);
