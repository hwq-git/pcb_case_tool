#pragma once
#include "mesh.h"

// 五种新增格式通过 mesh_io.cpp 分派：
//   FBX 7.x 二进制 / ASCII；COLLADA 1.4/1.5 .dae；STEP AP203/214 常见 B-rep 子集；
//   USDZ（ZIP + USDA 网格）/ 裸 .usda（可读写）；OpenVDB 二进制 FloatGrid 体素表面（只读）。
bool loadFBX (const std::string& path, Mesh& out, std::string* err);
bool loadDAE (const std::string& path, Mesh& out, std::string* err);
bool loadSTEP(const std::string& path, Mesh& out, std::string* err);
// 最近一次 loadSTEP 的丢面警告（未支持曲面 / 环解析失败），空串表示完整导入
std::string stepLoadWarning();
bool loadUSDZ(const std::string& path, Mesh& out, std::string* err);
bool loadVDB (const std::string& path, Mesh& out, std::string* err);
bool saveUSDA(const std::string& path, const Mesh& m, std::string* err);
bool saveUSDZ(const std::string& path, const Mesh& m, std::string* err);
