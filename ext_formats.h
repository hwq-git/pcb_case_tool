#pragma once
#include "mesh.h"

// 五种新增格式的只读加载器（均通过 mesh_io.cpp 分派）：
//   FBX 7.x 二进制 / ASCII；COLLADA 1.4/1.5 .dae；STEP AP203/214 常见 B-rep 子集；
//   USDZ（ZIP + USDA 网格）/ 裸 .usda；OpenVDB 二进制 FloatGrid 体素表面。
bool loadFBX (const std::string& path, Mesh& out, std::string* err);
bool loadDAE (const std::string& path, Mesh& out, std::string* err);
bool loadSTEP(const std::string& path, Mesh& out, std::string* err);
bool loadUSDZ(const std::string& path, Mesh& out, std::string* err);
bool loadVDB (const std::string& path, Mesh& out, std::string* err);
