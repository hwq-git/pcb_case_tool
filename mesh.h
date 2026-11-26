#pragma once
#include "math3d.h"
#include <string>
#include <vector>
#include <cstdint>

// 索引网格：顶点/法线数组 + 三角形索引
struct Mesh {
    std::vector<Vec3> pos;
    std::vector<Vec3> nor;
    std::vector<uint32_t> idx;
    std::string name;

    void clear() { pos.clear(); nor.clear(); idx.clear(); name.clear(); }
    size_t triCount() const { return idx.size()/3; }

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
    // 变换整个网格
    void translate(const Vec3& t);
};

bool loadSTL(const std::string& path, Mesh& out, std::string* err);
bool loadOBJ(const std::string& path, Mesh& out, std::string* err);
bool saveSTL(const std::string& path, const Mesh& m, std::string* err);
void meshBounds(const Mesh& m, Vec3& lo, Vec3& hi);
void mergeMesh(Mesh& dst, const Mesh& src);
