#include "ui_panel.h"

#ifdef PCB_ENABLE_IMGUI
#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include <cstdio>
#include <fstream>
#include <vector>

static void vecToArr(const Vec3& v, float a[3]) { a[0]=v.x; a[1]=v.y; a[2]=v.z; }
static Vec3 arrToVec(const float a[3]) { return Vec3(a[0],a[1],a[2]); }

bool UiPanel::init(void* nativeWindow, const std::string& fontPath) {
    ImGui::CreateContext();
    ImGuiIO& io=ImGui::GetIO();
    io.ConfigFlags|=ImGuiConfigFlags_NavEnableKeyboard;
    // 禁用 imgui.ini 自动保存：窗口位置/大小这类状态对本工具无关紧要，
    // 且只读/还原环境下写当前目录会失败（ImGui 静默失败，但避免无谓的写文件）。
    // 真正的配置是 config.ini（F5 热重载），不依赖 imgui.ini。
    io.IniFilename = nullptr;
    // 中文字体：系统黑体；缺字体时退回 ImGui 内置字形（英文仍可读）
    std::ifstream probe(fontPath.c_str());
    if (probe.good()) {
        ImFont* f=io.Fonts->AddFontFromFileTTF(fontPath.c_str(),17.0f,nullptr,
                                                io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
        (void)f;
    }
    // 关键：不让后端调用 glfwSet*Callback —— 本机 glfw3.dll 上会导致段错误。
    // 由 main.cpp 的 GLFW 回调显式转发事件即可。
    bool ok=ImGui_ImplGlfw_InitForOpenGL((GLFWwindow*)nativeWindow,false);
    if (!ok) return false;
    ok=ImGui_ImplOpenGL3_Init("#version 330");
    mReady=ok;
    return ok;
}
void UiPanel::shutdown() {
    if (!mReady) return;
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
}
void UiPanel::syncFrom(const CaseConfig& cfg) { mEdit=cfg; }
void UiPanel::syncSliceFrom(const SliceConfig& cfg) { mSliceEdit=cfg; }
void UiPanel::beginFrame() {
    if (!mReady) return;
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
}
void UiPanel::draw(const CaseConfig& cfg, const std::vector<UiModelItem>& models,
                   int active, const UiSliceInfo& slice, const Callbacks& cb) {
    if (!mReady || !mVisible) return;
    (void)cfg;
    static char exportExt[16]="stl";
    static const char* shapes[]={"box","sphere","ellipsoid","keycap","plate"};
    int shapeIdx=0;
    for (int i=0;i<5;++i) if (mEdit.shape==shapes[i]) { shapeIdx=i; break; }
    float caseC[3],boardC[3],keepC[3],modelC[3],gridC[3];
    vecToArr(mEdit.caseColor,caseC); vecToArr(mEdit.boardColor,boardC);
    vecToArr(mEdit.keepoutColor,keepC); vecToArr(mEdit.modelColor,modelC);
    vecToArr(mEdit.gridColor,gridC);

    ImGui::SetNextWindowPos(ImVec2(16,58),ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(430,620),ImGuiCond_FirstUseEver);
    ImGui::Begin("参数面板 (ImGui) - I 键关闭", &mVisible);
    ImGui::TextWrapped("修改后立即点「应用并重建」；ini 文件 + F5 热重载方案始终保留。");
    ImGui::Separator();
    if (ImGui::CollapsingHeader("3D 打印切片",ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::InputFloat("层高 (mm)", &mSliceEdit.layerHeight, 0.05f, 0.0f, "%.3f");
        ImGui::InputFloat("线宽 (mm)", &mSliceEdit.lineWidth, 0.05f, 0.0f, "%.3f");
        ImGui::InputInt("外壳圈数", &mSliceEdit.shellCount);
        float pct = mSliceEdit.infillDensity * 100.0f;
        if (ImGui::SliderFloat("填充密度 %", &pct, 0.0f, 100.0f, "%.0f%%"))
            mSliceEdit.infillDensity = pct / 100.0f;
        ImGui::InputFloat("填充角度 (度)", &mSliceEdit.infillAngle);
        ImGui::InputInt("顶底实心层数", &mSliceEdit.solidLayers);
        ImGui::Checkbox("G-code 中 XY 居中", &mSliceEdit.centerXY);
        if (ImGui::Button("应用参数并重新切片") && cb.applySlice) cb.applySlice(mSliceEdit);
        if (!slice.available) {
            ImGui::TextDisabled("（按 L 生成切片预览；P 导出 G-code）");
        } else {
            int layer = slice.layer;
            if (ImGui::SliderInt("预览层", &layer, 0, slice.count - 1) && cb.setSliceLayer)
                cb.setSliceLayer(layer);
            ImGui::TextDisabled("共 %d 层，当前层第 %d 层", slice.count, slice.layer + 1);
        }
        if (ImGui::Button("导出 G-code") && cb.exportSlice) cb.exportSlice(0);
        ImGui::SameLine();
        if (ImGui::Button("导出 SVG") && cb.exportSlice) cb.exportSlice(1);
        ImGui::SameLine();
        if (ImGui::Button("导出 DXF") && cb.exportSlice) cb.exportSlice(2);
        ImGui::TextDisabled("模型 Y -> 打印机 Z；切片用未简化的原始网格");
    }
    ImGui::Separator();
    if (ImGui::CollapsingHeader("外壳参数",ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Combo("shape", &shapeIdx, shapes, 5);
        mEdit.shape=shapes[shapeIdx];
        ImGui::InputFloat("板宽 boardW", &mEdit.boardW);
        ImGui::InputFloat("板深 boardD", &mEdit.boardD);
        ImGui::InputFloat("板厚 boardT", &mEdit.boardT);
        ImGui::InputFloat("元件高度 componentH", &mEdit.componentH);
        ImGui::InputFloat("间隙 clearance", &mEdit.clearance);
        ImGui::InputFloat("壁厚 wall", &mEdit.wall);
        ImGui::InputFloat("底厚 floor", &mEdit.floor);
        ImGui::InputFloat("顶盖厚 lid", &mEdit.lid);
        ImGui::Checkbox("启用顶盖", &mEdit.lidEnabled);
        ImGui::Checkbox("安装柱", &mEdit.postsEnabled);
        ImGui::InputFloat("柱外半径", &mEdit.postR);
        ImGui::InputFloat("柱孔半径", &mEdit.postHoleR);
        ImGui::InputFloat("球半径", &mEdit.radius);
        ImGui::InputFloat("椭球 X/Y/Z", &mEdit.radiusX);
        ImGui::SameLine(); ImGui::PushID(1); ImGui::InputFloat("##y", &mEdit.radiusY); ImGui::PopID();
        ImGui::SameLine(); ImGui::PushID(2); ImGui::InputFloat("##z", &mEdit.radiusZ); ImGui::PopID();
        ImGui::InputInt("球/椭球分段", &mEdit.segments);
        ImGui::InputFloat("键帽底宽/深", &mEdit.baseW);
        ImGui::SameLine(); ImGui::PushID(3); ImGui::InputFloat("##d", &mEdit.baseD); ImGui::PopID();
        ImGui::InputFloat("键帽顶收缩", &mEdit.topScale);
        ImGui::InputFloat("键帽高度", &mEdit.keyH);
        ImGui::InputFloat("平板宽/深/厚", &mEdit.plateW);
        ImGui::SameLine(); ImGui::PushID(4); ImGui::InputFloat("##pd", &mEdit.plateD); ImGui::PopID();
        ImGui::SameLine(); ImGui::PushID(5); ImGui::InputFloat("##pt", &mEdit.plateT); ImGui::PopID();
    }
    if (ImGui::CollapsingHeader("颜色")) {
        ImGui::ColorEdit3("外壳",caseC); ImGui::ColorEdit3("PCB 板",boardC);
        ImGui::ColorEdit3("元件占位",keepC); ImGui::ColorEdit3("导入模型",modelC);
        ImGui::ColorEdit3("网格",gridC);
        mEdit.caseColor=arrToVec(caseC); mEdit.boardColor=arrToVec(boardC);
        mEdit.keepoutColor=arrToVec(keepC); mEdit.modelColor=arrToVec(modelC);
        mEdit.gridColor=arrToVec(gridC);
    }
    if (ImGui::Button("应用并重建")) {
        if (cb.apply) cb.apply(mEdit);
    }
    ImGui::SameLine();
    if (ImGui::Button("从 ini 重载")) {
        if (cb.reload) cb.reload();
    }
    ImGui::Separator();
    if (ImGui::CollapsingHeader("已加载模型",ImGuiTreeNodeFlags_DefaultOpen)) {
        if (models.empty()) ImGui::TextDisabled("（未加载模型；按 O 打开或拖放文件）");
        for (size_t i=0;i<models.size();++i) {
            char label[256];
            std::snprintf(label,sizeof(label),"%s  (%zu 三角形)",models[i].name.c_str(),models[i].tris);
            bool selected=(active==(int)i);
            if (ImGui::Selectable(label,selected) && cb.select) cb.select((int)i);
        }
        if (ImGui::Button("显示全部") && cb.select) cb.select(-1);
        ImGui::InputText("导出格式",exportExt,sizeof(exportExt));
        ImGui::SameLine();
        if (ImGui::Button("导出") && cb.exportMesh) cb.exportMesh(exportExt);
        ImGui::TextDisabled("支持 stl / obj / ply / off / glb / gltf / usda / usd / usdz");
    }
    ImGui::End();
}
void UiPanel::endFrame() {
    if (!mReady) return;
    ImGui::Render();
    if (mVisible)
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}
bool UiPanel::wantCaptureKeyboard() const { return mReady && ImGui::GetIO().WantCaptureKeyboard; }
bool UiPanel::wantCaptureMouse() const { return mReady && ImGui::GetIO().WantCaptureMouse; }
bool UiPanel::wantTextInput() const { return mReady && ImGui::GetIO().WantTextInput; }
void UiPanel::onKey(void* w, int key, int scancode, int action, int mods) {
    if (mReady) ImGui_ImplGlfw_KeyCallback((GLFWwindow*)w,key,scancode,action,mods);
}
void UiPanel::onChar(void* w, unsigned int codepoint) {
    if (mReady) ImGui_ImplGlfw_CharCallback((GLFWwindow*)w,codepoint);
}
void UiPanel::onMouse(void* w, int button, int action, int mods) {
    if (mReady) ImGui_ImplGlfw_MouseButtonCallback((GLFWwindow*)w,button,action,mods);
}
void UiPanel::onCursor(void* w, double x, double y) {
    if (mReady) ImGui_ImplGlfw_CursorPosCallback((GLFWwindow*)w,x,y);
}
void UiPanel::onScroll(void* w, double x, double y) {
    if (mReady) ImGui_ImplGlfw_ScrollCallback((GLFWwindow*)w,x,y);
}

#else  // 未启用 ImGui：提供无副作用的降级实现

bool UiPanel::init(void*, const std::string&) { return false; }
void UiPanel::shutdown() {}
void UiPanel::syncFrom(const CaseConfig&) {}
void UiPanel::beginFrame() {}
void UiPanel::draw(const CaseConfig&, const std::vector<UiModelItem>&, int,
                   const UiSliceInfo&, const Callbacks&) {}
void UiPanel::syncSliceFrom(const SliceConfig&) {}
void UiPanel::endFrame() {}
bool UiPanel::wantCaptureKeyboard() const { return false; }
bool UiPanel::wantCaptureMouse() const { return false; }
bool UiPanel::wantTextInput() const { return false; }
void UiPanel::onKey(void*, int, int, int, int) {}
void UiPanel::onChar(void*, unsigned int) {}
void UiPanel::onMouse(void*, int, int, int) {}
void UiPanel::onCursor(void*, double, double) {}
void UiPanel::onScroll(void*, double, double) {}

#endif
