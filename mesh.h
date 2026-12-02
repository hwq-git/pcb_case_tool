#pragma once
#include "math3d.h"
#include <string>
#include <vector>
#include <cstdint>
#include <fstream>

// 跨平台文件打开：Windows 下把 UTF-8 路径转为宽字符，兼容含中文的路径
std::ifstream openMeshFile(const std::string& path, std::ios_base::openmode mode);
std::ofstream saveMeshFile(const std::string& path, std::ios_base::openmode mode);

// 解码后的贴图（RGBA8）。与图形 API 无关，可无头加载/自检。
struct MeshTexture {
    std::string name;
    std::vector<unsigned char> rgba;
    int width=0, height=0;
    bool flipY=false;      // glTF 纹理坐标原点在左上，采样时需翻转 V
};

// 索引网格：顶点/法线数组 + 三角形索引
struct Mesh {
    std::vector<Vec3> pos;
    std::vector<Vec3> nor;
    // 可选逐顶点颜色（0..1）。为空表示整件用统一颜色；
    // 非空时长度必须与 pos 一致，由 OBJ 顶点色 / MTL 材质色或导出回读填充。
    std::vector<Vec3> col;
    // 可选逐顶点 UV 与贴图索引。texId[i] 指向 textures，-1 表示该顶点不用贴图。
    // 三者（pos/uv/texId）长度一致时才参与渲染；textures 可跨 primitive / 模型合并。
    std::vector<Vec2> uv;
    std::vector<int> texId;
    std::vector<MeshTexture> textures;
    std::vector<uint32_t> idx;
    std::string name;

    void clear() { pos.clear(); nor.clear(); col.clear(); uv.clear(); texId.clear();
                   textures.clear(); idx.clear(); name.clear(); }
    size_t triCount() const { return idx.size()/3; }
    bool hasColors() const { return !col.empty() && col.size()==pos.size(); }
    bool hasUV() const { return !uv.empty() && uv.size()==pos.size(); }
    bool hasTextures() const { return !textures.empty() && !texId.empty()
                               && texId.size()==pos.size(); }

    void computeNormals();
    // 轴对齐盒子（24 顶点 / 36 索引，每面独立法线）
    void addBox(const Vec3& lo, const Vec3& hi);
    // 圆柱（实心，带上下盖）
    void addCylinder(float cx, float cz, float r, float y0, float y1, int seg);
    // 圆环柱（带中心孔，用于安装柱）
    void addTube(float cx, float cz, float rOut, float rIn, float y0, float y1, int seg);
    // UV 椭球（rx=ry=rz 即球），中心 (cx,cy,cz)，segU 经度段 / segV 纬度段
    void addEllipsoid(float cx, float cy, float cz, float rx, float ry, float rz, int segU, int segV);
    // 台体（键帽）：下底由 lo/hi 的 XZ 决定，上底在 hi.y 高度按 topScale 收缩
    void addFrustum(const Vec3& lo, const Vec3& hi, float topScale);
    // 通用六面体：顶点布局与 addBox 相同（0-3 为 wMin 面，4-7 为 wMax 面），
    // 但 8 个角可独立指定，用于生成带斜面的轮廓开孔墙段。
    // 法线由面几何计算；flip=true 表示局部坐标系相对世界系发生了反射，需反转绕序。
    void addHexahedron(const Vec3 p[8], bool flip = false);
    // 变换整个网格
    void translate(const Vec3& t);
};

// 顶点聚类简化：把空间划成体素，同体素顶点合并，去除退化面。
// 开放边（孔洞/接缝）上的顶点单独聚类，避免简化把孔边拉平。
// maxTris 为目标三角形上限；不超过上限时原样返回。
Mesh simplifyMesh(const Mesh& src, size_t maxTris);

// 按顶点角度加权重算法线：相比面积加权，对细长三角形更稳定。
// 仅更新 m.nor，保持拓扑不变。
void computeNormalsAngleWeighted(Mesh& m);

// 可选孔洞修复：把开放边串成环，按耳切补面（不自动调用，避免填掉设计上的开孔）。
// maxHoleEdges 为单个环允许的最大边数；返回是否至少补了一个洞。
bool fillMeshHoles(Mesh& m, size_t maxHoleEdges);

bool loadSTL(const std::string& path, Mesh& out, std::string* err);
bool loadOBJ(const std::string& path, Mesh& out, std::string* err);
bool saveSTL(const std::string& path, const Mesh& m, std::string* err);
bool saveOBJ(const std::string& path, const Mesh& m, std::string* err);
// 统一格式分派（STL/OBJ/PLY/OFF/glTF/GLB）见 mesh_io.h
void meshBounds(const Mesh& m, Vec3& lo, Vec3& hi);
void mergeMesh(Mesh& dst, const Mesh& src);
