#pragma once
#include "mesh.h"
#include <string>

// PLY: ASCII 与 binary_little_endian，顶点 x/y/z、法线 nx/ny/nz、颜色 red/green/blue；
// 面支持 list <count类型> <index类型> vertex_indices，多边形按 fan 三角化。
bool loadPLY(const std::string& path, Mesh& out, std::string* err);
bool savePLY(const std::string& path, const Mesh& m, std::string* err);

// OFF: 支持 OFF / COFF / NOFF，多边形面按 fan 三角化。
bool loadOFF(const std::string& path, Mesh& out, std::string* err);
bool saveOFF(const std::string& path, const Mesh& m, std::string* err);

// glTF 2.0: .gltf（.data URI 或同目录 .bin）与 .glb（二进制容器）。
// 读取 POSITION / NORMAL / COLOR_0 / indices，支持节点 matrix / TRS，多 primitive 合并。
bool loadGLTF(const std::string& path, Mesh& out, std::string* err);
bool saveGLTF(const std::string& path, const Mesh& m, std::string* err);  // 内嵌 base64 buffer
bool saveGLB(const std::string& path, const Mesh& m, std::string* err);
