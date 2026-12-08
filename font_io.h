#pragma once
#include <string>
#include <vector>
#include <cstdint>

// 跨平台字体加载与文字光栅化（基于 vendored stb_truetype）。
// 用途：HUD 状态栏 / 帮助面板的中文文字渲染，替换 Windows GDI。
// 字体按平台探测候选路径；找不到时回退到内置英文（ASCII 可渲染）。

// 探测系统可用的中文字体路径（Windows simhei / Linux wqy-noto / macOS PingFang）。
// 返回空串表示没找到（调用方应回退英文）。
std::string findSystemCJKFont();

// 字体句柄：一次加载，多次光栅化。
struct FontHandle;

// 从字体文件加载（path 为空则尝试系统探测）。返回 nullptr 表示失败。
FontHandle* fontLoad(const std::string& path);
void fontFree(FontHandle* f);

// 光栅化一行 UTF-8 文字到 RGBA 位图（自上而下、每像素 4 字节 RGBA）。
// 返回 false 表示字体未就绪（调用方回退）。
// outW/outH 输出位图尺寸；sizePx 为字号；color 为 0xRRGGBB。
bool fontRasterizeLine(FontHandle* f, const std::string& utf8, int sizePx,
                       unsigned int color, bool bold, bool right,
                       int targetW, std::vector<unsigned char>& outRGBA,
                       int& outW, int& outH);
