# PCB Case Tool — 新分支交接文档

> **用途**：`dev/next-stage` 分支的接手入口，读完本文再动手；完整历史、踩坑与文件索引见 [`PROJECT_STATUS.md`](PROJECT_STATUS.md)。
> **分支**：`dev/next-stage`，基线提交 `ee0c5a8`（从 `master` 切出，工作区干净）。
> **更新时间**：2026-11-27。

---

## 1. 项目定位（已收敛，不是待办清单）

最终范围：**查看 3D 文件 + 给自己的 PCB 板建模外壳**。

曾经讨论过但已明确放弃，不要再作为待办提出：

- 动画 / 关键帧 / 时间轴 / 编辑器编辑态（选择、gizmo、撤销栈）/ 对标 Blender
- PBR、光追、阴影贴图、全屏后处理
- 迁回纯 C（现有 C++11 已跑通 OpenGL，复用 `blackhole_simulation` 的 `Vec3`/`Mat4`）
- 引入 ImGui（UCRT64 未安装；用「ini 配置 + 快捷键」替代，保持零外部 UI 依赖）

---

## 2. 当前功能快照（均已实测）

- **3D 查看**：STL 二进制/ASCII、OBJ（`v/vt/vn`、负索引、BOM、CRLF）；中文/空格路径走宽字符；拖放与命令行可一次打开多个模型并排显示；超 4 万面自动简化**仅用于显示**，导出写回未简化原始网格。
- **参数化建模**：`config.ini` 控制板尺寸、安装孔、矩形/圆/椭圆/多边形开孔；5 种形状预设（box/sphere/ellipsoid/keycap/plate）；底盒与顶盖分件导出；STL / OBJ 导出、另存为。
- **颜色渲染（最新）**：OBJ 顶点色 `v x y z r g b`、同目录 MTL `Kd`；ini 中 `case_color`/`board_color`/`keepout_color`/`model_color`/`grid_color`（`#RRGGBB` 或 `r,g,b`），F5 生效；**C** 键切换自带颜色与统一颜色；OBJ 导出保留颜色，STL 不保留。
- **交互**：左键转 / 右键平移 / 滚轮缩放；`F5` 重建、`O` 打开、`[ ]` 切换、`A` 全部、`S/E` 导出、`Shift+S/E` 分件、`Ctrl+S` 另存为、`C` 颜色、`W/B/K/G/R/H`。
- **窗口内 HUD**：GDI 画中文到纹理 + 屏幕空间 quad，顶部信息条、底部消息历史、按 H 帮助面板。

---

## 3. 环境与一键复现

- 硬件：i3-2370M / 8GB / HD3000（硬件只到 GL 3.1，靠 Mesa llvmpipe 提供 GL 3.3 Core）。
- 工具链：MSYS2 UCRT64 `/c/msys64/ucrt64`，GCC 16.2、CMake 4.5、Python 3.13；依赖 glfw3 / GLEW / OpenGL，由 CMake 查找。

```bash
cd pcb_case_tool
./build_mingw.sh                   # 编译 + 自动跑 selftest + 复制 exe
./run.sh                           # 启动，必须走这个
./run.sh config_colors.ini         # 彩色外壳演示
./run.sh test_color_model.obj      # 直接打开彩色模型
python gui_capture.py gui_shots_color color_case color_mtl color_vc
```

**四个硬性注意**：

1. **必须 `./run.sh` 启动**：直接双击 exe 会走 ZINK/Vulkan 后端，窗口创建失败或黑屏。
2. **编译前关掉正在运行的 `pcb_case.exe`**：exe 被占用时复制失败，会一直跑旧版本。
3. `build_mingw.sh` 开头 `rm -rf build`：临时脚本放项目根目录，别放 `build/`。
4. 构建脚本在复制 exe 前跑 `selftest.exe`（**97 项**），失败即中断、exe 不更新——这是设计，不是故障。

---

## 4. 验证状态

- `build_mingw.sh` 编译通过；`selftest` **97 通过 / 0 失败**（配置、绕序、开孔射线、分件一致性、STL/OBJ 回读、中文路径、颜色链路）。
- GUI 实拍确认：MTL 模型上半红/下半青、顶点色模型渐变；按 C 后变统一蓝色；`config_colors.ini` 显示紫色外壳与开孔处绿色 PCB。
- 截图在 `gui_shots_color/`，预览图 `preview_color.png`。

---

## 5. 已知限制与工程债

- 开孔轮廓按竖直线截面取外包区间，**只适合凸轮廓**；凹多边形凹陷会被填平。圆/椭圆孔是正多边形近似，不引入 CSG。
- `keycap` 无圆角/碗形顶面；安装柱只有固定圆柱/圆环柱。
- 查看器**不编辑导入网格**：无选择、无变换、无修复、无测量。
- 渲染为单方向光 Blinn-Phong：支持顶点色与 MTL `Kd`，**不支持贴图 / 法线贴图 / 完整 MTL 材质**；STL 不携色。
- `MAX_TRIS = 40000` 硬编码在 `main.cpp`；简化结果仅用于显示。
- HUD 依赖 Windows GDI（`gdi32`），文件对话框依赖 `comdlg32`。
- `main.cpp` 渲染/交互/加载/导出仍混在一起，未分层；文档与代码同步靠人工。
- GUI 参数编辑面板有意不做：改参数仍是「改 ini → F5」。

---

## 6. 下一步建议（按性价比）

1. `main.cpp` 分层：把加载/导出/模型管理拆出独立模块。
2. 凹轮廓支持：按 even-odd 多区间生成实心段（不要为此引入 CSG 库）。
3. `O` 键多选打开补一次 GUI 实拍；旧预览图用 `gui_capture.py` 重拍统一风格。
4. 颜色可选增强：STL 二进制属性位颜色、MTL 多文件/贴图——**先确认需求再做**。

**接手前必读**：`PROJECT_STATUS.md` 第 1 节（不要重启的方向）与第 5 节（踩过的坑）；几何改动后必须跑 `selftest` 的绕序检查。

---

## 7. 关键文件

| 文件 | 作用 |
|---|---|
| `main.cpp` | 渲染循环、轨道相机、快捷键、拖放、加载/导出入口 |
| `mesh.h/cpp` | 网格结构（含可选 `col`）、几何图元、STL/OBJ 读写、简化 |
| `case_builder.h/cpp` | 配置解析（含颜色）、轮廓开孔、5 种形状、分件生成 |
| `hud.h/cpp` / `file_dialog.h/cpp` | GDI 文字 HUD / Windows 原生文件对话框 |
| `selftest.cpp` / `gui_capture.py` | 97 项无头自检 / GUI 实拍脚本 |
| `config*.ini` | 默认与示例配置（含 `config_colors.ini`） |
| `test_color_model.obj/.mtl`、`test_vertex_color.obj` | 颜色演示模型 |
| `PROJECT_STATUS.md` | 详细状态与踩坑记录（接手前通读） |
| `HANDOVER.md` | 本文，新分支接手入口 |
