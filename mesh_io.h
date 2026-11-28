#pragma once
#include "mesh.h"
#include <string>
#include <vector>

// 统一格式入口：按扩展名分派到 STL / OBJ / PLY / OFF / glTF / GLB / FBX / DAE /
// STEP(step,stp) / USDZ(usdz,usda) / VDB。后五种为只读导入，导出仍为前六种。
// 加载返回是否成功；失败时 err 给出可读原因。导出同理，未知扩展名返回 false。
bool loadMeshAuto(const std::string& path, Mesh& out, std::string* err);
bool saveMeshAuto(const std::string& path, const Mesh& m, std::string* err);

// 供文件对话框 / 帮助文本使用的格式列表
std::vector<std::string> supportedLoadExtensions();
std::vector<std::string> supportedSaveExtensions();
std::string loadFilterText();   // Win32 OPENFILENAMEW lpstrFilter 风格（UTF-8）
std::string saveFilterText();
