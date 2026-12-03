#pragma once
#include "mesh.h"
#include <string>
#include <vector>

// 统一格式入口：按扩展名分派到 STL / OBJ / PLY / OFF / glTF / GLB / FBX / DAE /
// STEP(step,stp) / USD(usdz,usda,usd) / VDB。FBX/DAE/STEP/VDB 为只读导入；
// USD 三种扩展名均可读，其中 .usd 仅支持文本层，二进制 crate 会给出明确报错。
// 加载返回是否成功；失败时 err 给出可读原因。导出同理，未知扩展名返回 false。
bool loadMeshAuto(const std::string& path, Mesh& out, std::string* err);
bool saveMeshAuto(const std::string& path, const Mesh& m, std::string* err);

// 最近一次 loadMeshAuto 的「部分成功」警告（目前由 STEP 丢面产生），空串表示无警告
std::string lastLoadWarning();

// 供文件对话框 / 帮助文本使用的格式列表
std::vector<std::string> supportedLoadExtensions();
std::vector<std::string> supportedSaveExtensions();
std::string loadFilterText();   // Win32 OPENFILENAMEW lpstrFilter 风格（UTF-8）
std::string saveFilterText();
// 与 saveFilterText() 的过滤器一一对应、同序的默认后缀（无扩展名时补全用）
std::vector<std::string> saveFilterDefaultExtensions();
