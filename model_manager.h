#pragma once
#include "mesh.h"
#include <cstddef>
#include <string>
#include <vector>

// 查看模式下的一个已加载模型：display 用于显示（可能简化），full 用于导出（未简化）。
struct LoadedModel {
    std::string path;
    std::string baseName;
    Mesh display;
    Mesh full;
    size_t origTris=0;
    bool simplified=false;
    float halfW=0;
};

struct OpenReport {
    size_t loaded=0, failed=0;
    size_t origTris=0, shownTris=0;
    size_t simplified=0, colored=0, textured=0;
    std::vector<std::string> errors;
    std::vector<std::string> warnings;   // 加载成功但内容不完整（如 STEP 丢面）
};

// 模型集合管理：与渲染/HUD 无关，可在无头自检里直接测试。
class ModelManager {
public:
    explicit ModelManager(size_t maxTris=40000) : mMaxTris(maxTris) {}

    void clear();
    // 默认把模型 XZ 居中、底面贴地并并排摆放；开启后保留文件原始坐标（便于回写 CAD）
    void setPreserveOriginalCoords(bool on) { mPreserveCoords = on; }
    bool preserveOriginalCoords() const { return mPreserveCoords; }
    OpenReport openFiles(const std::vector<std::string>& paths);
    bool empty() const { return mModels.empty(); }
    size_t count() const { return mModels.size(); }
    int activeIndex() const { return mActive; }
    void selectNext(int delta);
    void selectIndex(int index);
    void selectAll();
    const Mesh& displayMesh() const { return mDisplay; }
    Mesh exportMesh() const;
    std::string activeName() const;
    std::vector<std::string> names() const;
    size_t triCount(int index) const;
    static std::string baseName(const std::string& path);

private:
    void refreshDisplay();
    std::vector<LoadedModel> mModels;
    Mesh mDisplay;
    int mActive=-1;
    size_t mMaxTris;
    bool mPreserveCoords=false;
};
