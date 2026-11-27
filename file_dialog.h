#pragma once
#include <string>
#include <vector>

// 把 GLFW 窗口的原生 HWND 交给对话框，避免文件对话框被主窗口挡住
void setDialogOwner(void* hwnd);
// 打开一个或多个 3D 模型（STL/OBJ/PLY/OFF/glTF/GLB）与贴图图片（可多选），返回 UTF-8 路径；取消返回空列表
std::vector<std::string> pickOpenModels();
// 另存为：返回用户选的 UTF-8 路径（无扩展名时按过滤器补格式），取消返回空串
std::string pickSavePath(const std::string& defaultName);
