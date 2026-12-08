#include "file_dialog.h"
#include "mesh_io.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

// 跨平台文件对话框：vendored tinyfiledialogs（单文件 C 库）。
// Windows 走 Win32 公共对话框，Linux 走 zenity/kdialog，macOS 走 applescript，
// 无图形环境时回退控制台输入。返回 UTF-8 路径（tinyfiledialogs 内部处理编码）。
// 替换原来的 Win32 OPENFILENAMEW 实现，解除 comdlg32 依赖。

extern "C" {
#include "third_party/tinyfiledialogs/tinyfiledialogs.h"
}

void setDialogOwner(void*) {}  // tinyfiledialogs 自管理父窗口，无需 HWND

static std::string lowerExt(const std::string& p) {
    size_t slash=p.find_last_of("\\/");
    size_t dot=p.find_last_of('.');
    if (dot==std::string::npos || (slash!=std::string::npos && dot<slash)) return "";
    std::string e=p.substr(dot+1);
    for (size_t i=0;i<e.size();++i) e[i]=(char)std::tolower((unsigned char)e[i]);
    return e;
}
static bool hasExt(const std::string& p) {
    size_t slash=p.find_last_of("\\/");
    size_t dot=p.find_last_of('.');
    return dot!=std::string::npos && (slash==std::string::npos || dot>slash+1);
}

// 打开过滤器：模型扩展名 + 贴图扩展名（分开成 pattern 数组）
static std::vector<std::string> buildOpenPatterns() {
    std::vector<std::string> p;
    for (const std::string& e : supportedLoadExtensions())
        p.push_back("*." + e);
    // 贴图（拖放/打开图片与模型一起查看）
    const char* tex[] = {"png","jpg","jpeg","bmp","tga","gif"};
    for (const char* t : tex) p.push_back(std::string("*.") + t);
    return p;
}

std::vector<std::string> pickOpenModels() {
    std::vector<std::string> out;
    std::vector<std::string> pats = buildOpenPatterns();
    std::vector<const char*> pp;
    for (const std::string& s : pats) pp.push_back(s.c_str());

    const char* res = tinyfd_openFileDialog(
        "打开 3D 模型（可多选）", "", (int)pp.size(), pp.data(),
        "3D 模型 / 贴图", 1 /* 允许多选 */);
    if (!res) return out;

    // 多选返回用 '|' 分隔
    std::string all = res;
    size_t pos = 0;
    while (pos <= all.size()) {
        size_t end = all.find('|', pos);
        if (end == std::string::npos) end = all.size();
        std::string one = all.substr(pos, end - pos);
        if (!one.empty()) out.push_back(one);
        if (end == all.size()) break;
        pos = end + 1;
    }
    return out;
}

std::string pickSavePath(const std::string& defaultName) {
    std::vector<std::string> pats;
    for (const std::string& e : saveFilterDefaultExtensions())
        pats.push_back("*." + e);
    std::vector<const char*> pp;
    for (const std::string& s : pats) pp.push_back(s.c_str());

    const char* res = tinyfd_saveFileDialog(
        "导出模型（可改文件名与格式）", defaultName.c_str(),
        (int)pp.size(), pp.data(), "模型文件");
    if (!res) return "";

    std::string path = res;
    if (!hasExt(path)) {
        std::vector<std::string> exts = saveFilterDefaultExtensions();
        path += "." + (exts.empty() ? "stl" : exts[0]);
    }
    return path;
}
