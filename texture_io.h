#pragma once
#include "mesh.h"
#include <string>
#include <vector>

// 图像解码：PNG / JPEG / BMP / TGA / GIF / PNM / PSD / PIC / HDR（vendored stb_image）。
// 解码为 RGBA8，与 OpenGL 无关，可在无头自检里直接运行。
bool decodeImageBytes(const std::vector<unsigned char>& bytes, const std::string& name,
                      bool flipY, MeshTexture& out, std::string* err);
bool loadTextureFile(const std::string& path, bool flipY, MeshTexture& out, std::string* err);

// 给网格套用一张贴图；已有 UV 时直接复用，否则按 XZ 包围盒生成平面 UV。
// 返回是否有顶点被赋予贴图。
bool applyTextureToMesh(Mesh& m, const MeshTexture& tex);

std::vector<std::string> supportedTextureExtensions();
bool isTexturePath(const std::string& path);
