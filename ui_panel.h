#pragma once
#include "case_builder.h"
#include "slicer.h"
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

struct UiModelItem {
    std::string name;
    size_t tris=0;
};

struct UiSliceInfo {
    bool available;
    int layer;
    int count;
    UiSliceInfo() : available(false), layer(0), count(0) {}
};

// ImGui 参数面板的薄封装。未启用 PCB_ENABLE_IMGUI 时所有方法为 no-op，
// 「配置文件 ini + 快捷键」方案始终可用、始终保留。
class UiPanel {
public:
    struct Callbacks {
        std::function<void(const CaseConfig&)> apply;
        std::function<void()> reload;
        std::function<void(int)> select;                    // -1 = 全部
        std::function<void(const std::string&)> exportMesh; // 扩展名
        std::function<void(const SliceConfig&)> applySlice; // 应用切片参数并重新切片
        std::function<void(int)> setSliceLayer;             // 绝对层号
        std::function<void(int)> exportSlice;               // 0=gcode 1=svg 2=dxf
    };
    bool init(void* nativeWindow, const std::string& fontPath);
    void shutdown();
    void syncFrom(const CaseConfig& cfg);
    void syncSliceFrom(const SliceConfig& cfg);
    void beginFrame();
    void draw(const CaseConfig& cfg, const std::vector<UiModelItem>& models,
              int active, const UiSliceInfo& slice, const Callbacks& cb);
    void endFrame();
    // 主程序把 GLFW 事件转发给 ImGui（不采用后端自动接管回调，兼容本机 GLFW）
    void onKey(void* window, int key, int scancode, int action, int mods);
    void onChar(void* window, unsigned int codepoint);
    void onMouse(void* window, int button, int action, int mods);
    void onCursor(void* window, double x, double y);
    void onScroll(void* window, double x, double y);
    bool wantCaptureKeyboard() const;
    bool wantCaptureMouse() const;
    bool wantTextInput() const;
    void toggle() { if (mReady) mVisible=!mVisible; }
    bool visible() const { return mReady && mVisible; }
private:
    bool mReady=false;
    bool mVisible=false;
    CaseConfig mEdit;
    SliceConfig mSliceEdit;
};
