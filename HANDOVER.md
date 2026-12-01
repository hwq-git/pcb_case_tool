# PCB Case Tool — 新分支交接文档

> **用途**：`dev/3d-slicing` 分支的接手入口，读完本文再动手；完整历史、踩坑与文件索引见 [`PROJECT_STATUS.md`](PROJECT_STATUS.md)。
> **分支**：`dev/3d-slicing`，从 `dev/next-stage` 的 `f1ef23f` 切出；本轮新增 3D 打印切片功能。
> **更新时间**：2026-12-01（修复 STEP 孔壁锥化并补齐圆柱孔壁网格，参考 assimp/tinygltf/IfcOpenShell 补齐格式细节；自检扩到 192 项）。

---

## 1. 项目定位（已收敛，不是待办清单）

最终范围：**查看 3D 文件 + 给自己的 PCB 板建模外壳**。

曾经讨论过但已明确放弃，不要再作为待办提出：

- 动画 / 关键帧 / 时间轴 / 编辑器编辑态（选择、gizmo、撤销栈）/ 对标 Blender
- PBR、光追、阴影贴图、全屏后处理
- 迁回纯 C（现有 C++11 已跑通 OpenGL，复用 `blackhole_simulation` 的 `Vec3`/`Mat4`）
- **把 ImGui 当作唯一 UI**：现已 vendored 官方 ImGui v1.90.9 作为**可选**参数面板；`config.ini` + 快捷键方案始终保留，编译可用 `-DPCB_ENABLE_IMGUI=OFF` 关掉面板

---

## 2. 当前功能快照（均已实测）

- **3D 查看**：STL（二进制/ASCII）、OBJ、PLY（ASCII + binary_little_endian）、OFF/COFF/NOFF、glTF 2.0（`.gltf` data URI / 同目录 `.bin`）、GLB（**含 CPU 蒙皮静止姿态**：`JOINTS_0`/`WEIGHTS_0`/IBM，不播动画）、**FBX 7.x / DAE / STEP(STP) / USDZ / VDB（只读）**；OBJ+MTL 的 `map_Kd` 与 glTF 基础色贴图（PNG/JPEG 等，vendored stb_image）；图片可与模型一起打开作为显式贴图；中文/空格路径走宽字符；拖放与命令行可一次打开多个模型并排显示；超 4 万面自动简化**仅用于显示**，导出写回未简化原始网格。
- **参数化建模**：`config.ini` 控制板尺寸、安装孔、矩形/圆/椭圆/多边形开孔；5 种形状预设；底盒与顶盖分件导出。
- **颜色渲染**：OBJ 顶点色 `v x y z r g b`、MTL `Kd`、PLY uchar 颜色、COFF、glTF `COLOR_0` / `baseColorFactor`；ini 配色 F5 生效；**C** 切换自带颜色与统一颜色。
- **ImGui 参数面板（可选）**：按 **I** 打开/关闭；直接编辑 shape、尺寸、颜色并「应用并重建」，「从 ini 重载」回到配置文件；面板内可选模型与导出格式。不写回 ini。
- **3D 打印切片**：按 **L** 沿模型 Y 轴切片并叠加层轮廓预览（橙色当前层 / 蓝色相邻层，首次落在中间层），`,` / `.` 翻层，**F6** 重切；**P** 导出 G-code（外壳偏移 + 光栅填充 + 顶底实心 + 挤出量 E），**Shift+P** / **Ctrl+Shift+P** 导出 SVG / DXF 叠层轮廓。切片用未简化原始网格；模型 Y → 打印机 Z，G-code 毫米 / M82 / G28 / `;LAYER:n` / M84。
- **交互**：左键转 / 右键平移 / 滚轮缩放；`F5` 重建、`O` 打开、`[ ]` 切换、`A` 全部、`S/E` 导出、`Shift+S/E` 分件、`Ctrl+S` 另存为、`C` 颜色、`W/B/K/G/R/H`、`I` ImGui、`L/F6/,/.` 切片、`P` 切片导出。
- **窗口内 HUD**：GDI 画中文到纹理 + 屏幕空间 quad，顶部信息条、底部消息历史、按 H 帮助面板。
- **分层**：`mesh_io.cpp` 统一格式分派，`ply_off_io.cpp` / `gltf_io.cpp` 新格式，`model_manager.cpp` 模型集合管理；`main.cpp` 只剩渲染与交互。

---

## 3. 环境与一键复现

- 硬件：i3-2370M / 8GB / HD3000（硬件只到 GL 3.1，靠 Mesa llvmpipe 提供 GL 3.3 Core）。
- 工具链：MSYS2 UCRT64 `/c/msys64/ucrt64`，GCC 16.2、CMake 4.5、Python 3.13；依赖 glfw3 / GLEW / OpenGL；ImGui 为 vendored 源码，无需系统包。

```bash
cd pcb_case_tool
./build_mingw.sh                   # 编译 + 自动跑 selftest + 复制 exe
./run.sh                           # 启动，必须走这个
./run.sh config_colors.ini         # 彩色外壳演示
./run.sh demo_model.ply demo_model.glb   # 新格式直接打开
python gui_capture.py gui_shots_new imgui formats
python gui_capture.py gui_shots_slice slice slice_export slice_imgui   # 切片预览/导出/面板实拍
```

**五个硬性注意**：

1. **必须 `./run.sh` 启动**：直接双击 exe 会走 ZINK/Vulkan 后端，窗口创建失败或黑屏。
2. **编译前关掉正在运行的 `pcb_case.exe`**：exe 被占用时复制失败，会一直跑旧版本。
3. `build_mingw.sh` 开头 `rm -rf build`：临时脚本放项目根目录，别放 build/。
4. 构建脚本在复制 exe 前跑 `selftest.exe`（**192 项**），失败即中断、exe 不更新——这是设计不是故障。
5. ImGui 后端**不能调用 `glfwSet*Callback`**（本机 `glfw3.dll` 会段错误）；事件从 `main.cpp` 回调显式转发给 `UiPanel::onKey/onChar/onMouse/onCursor/onScroll`。传给 `UiPanel::init` 的必须是 `GLFWwindow*`，不是 HWND。

---

## 4. 验证状态

- `build_mingw.sh` 编译通过；`selftest` **192 通过 / 0 失败**（原 182 项 + 格式/孔壁专项 10 项）。
- 关闭 ImGui 的降级构建 `-DPCB_ENABLE_IMGUI=OFF` 已用本轮代码重建，192 项自检全过、exe 正常生成；切片、蒙皮与贴图都不依赖 ImGui，快捷键与导出在无面板构建下同样可用。
- GUI 实拍：`gui_shots_new/shot_imgui.png`、`shot_imgui_closed.png`、`shot_formats.png`（上一轮）。
- 切片实拍：`gui_shots_slice/shot_slice.png`（状态栏「切片 54/107 层」，模型腰部橙色/蓝色轮廓）、`shot_slice_next.png`、`shot_slice_off.png`、`shot_slice_export.png`（三种格式均导出成功）、`shot_slice_imgui.png`（面板顶部切片参数区）。
- 蒙皮实拍：`gui_shots_skin/shot_gltf.png`、`shot_glb.png`（角色与伞清晰可见）。
- 贴图实拍：`gui_shots_texture/shot_gltf.png`、`shot_glb.png`（泳装/伞彩色贴图）、`shot_obj.png`（OBJ 四色棋盘）、`shot_external.png`（模型 + 独立 PNG）、`shot_gltf_c_off.png`（`C` 关闭顶点色后贴图仍在）。
- 本轮修复实拍：`gui_shots_texture_fix/shot_user_texture.png`、`shot_angle2.png`（用户 GLB 正面：泳装/伞贴图方向与颜色与参考一致，不再发白）、`shot_external_front.png`（模型 + 独立图片，贴图沿 UV 连续分布，无随机三角形色块）；`gui_capture.py user_texture` 场景可用 `PCB_CAPTURE_FILES` 指定任意模型/贴图路径复现。
- OBJ 贴图实拍：`gui_shots_nezha/final2.png`（哪吒 OBJ + 原始 `material_0.png`，正面五官/黑发/铠甲/混天绫/莲花全部正确）、`regression_swimsuit.png`（泳装 GLB 未被破坏）。复现：`PCB_CAPTURE_FILES="<obj路径>;<png路径>" python gui_capture.py <输出目录> user_texture`。
- 新格式实拍：`gui_shots_ext/shot_user_texture.png`（五模型并排，HUD 44 三角形）与 `single_fbx/dae/step/usdz/vdb.png`（逐格式）。夹具 `ext_demo.*` 可直接拖放；新格式只读，边界见 `PROJECT_STATUS.md` 3.14。
- 临时自检产物 `selftest_slice.*` / `slice_output.*` / `tmp_*` 已加入 `.gitignore`。
- 旧截图仍在 `gui_shots/`、`gui_shots_color/`。

---

## 5. 已知限制与工程债

- 开孔轮廓按竖直线截面取外包区间，**只适合凸轮廓**；凹多边形凹陷会被填平。圆/椭圆孔是正多边形近似，不引入 CSG。
- `keycap` 无圆角/碗形顶面；安装柱只有固定圆柱/圆环柱。
- 查看器**不编辑导入网格**：无选择、无变换、无修复、无测量。
- 渲染为单方向光 Blinn-Phong：支持顶点色 / MTL `Kd` / PLY / COFF / `COLOR_0` / **基础色贴图**（glTF 与 OBJ MTL，vendored stb_image）；**不支持法线贴图 / 粗糙度 / 自发光 / 完整 MTL**。
- glTF 读取只处理三角形列表（mode=4），**骨骼只还原静止姿态（CPU 蒙皮），不播动画、不做逐帧变形**；贴图只显示基础色，不读法线/粗糙度/自发光贴图、不读多场景；PLY 导出为 ASCII（载入支持 ASCII 与 binary_little_endian）。
- 五种新格式只读：FBX 限 7.x 静态网格，STEP 支持平面 / 圆柱 / 圆锥 B-rep 面与内孔（B 样条曲面仍不支持），USDZ 限 USDA 文本层，VDB 为体素立方体表面；均不能作为导出目标。
- HUD 依赖 GDI（`gdi32`），文件对话框依赖 `comdlg32`；ImGui 中文字体依赖 `C:/Windows/Fonts/simhei.ttf`，缺失时退回内置英文字形。
- `MAX_TRIS` 现在是 `ModelManager` 构造参数（默认 40000），不再硬编码在 `main.cpp`。
- **切片是实用子集，不是完整切片器**：轮廓缝合依赖截面线段端点精确重合，自相交/非流形网格会得到错误轮廓；偏移用角平分线法，尖角会限幅。无回抽 / 多材料 / 支撑 / 打印速度分层 / 桥接；填充是单向光栅（层间不交替角度）。G-code 是「可打印的几何骨架」，生产前建议在专业切片软件里核对参数。
- 文档与代码同步靠人工；无 CI。

---

## 6. 下一步建议（按性价比）

1. 切片填充优化：层间交替角度、轮廓/填充搭接、回抽与首层附加实心，提升 G-code 实际可打印性。
2. 凹轮廓支持：按 even-odd 多区间生成实心段（不要为此引入 CSG 库）。
3. glTF 扩展：读外部 `.bin` 的多 buffer、法线/粗糙度/自发光贴图（基础色贴图已支持）。
4. ImGui 面板增加「保存当前参数到新 ini」按钮（当前只应用内存，不写回 ini）。
5. ~~用 `-DPCB_ENABLE_IMGUI=OFF` 重跑自检~~ ✅ 已完成，192 项全绿。
6. glTF 动画姿势（贴图已支持基础色；动画仍只还原静止姿态）。

**接手前必读**：`PROJECT_STATUS.md` 第 1 节（不要重启的方向）与第 5 节（踩过的坑）；几何改动后必须跑 `selftest` 的绕序检查。

---

## 7. 关键文件

| 文件 | 作用 |
|---|---|
| `main.cpp` | 渲染循环、轨道相机、快捷键、事件转发；加载/导出已拆出 |
| `mesh_io.h/cpp` | 12 种读取 / 6 种写出统一分派、文件对话框过滤器文本 |
| `mesh_formats.h` / `ply_off_io.cpp` / `gltf_io.cpp` | PLY / OFF / glTF-GLB 读写 |
| `ext_formats.h` / `ext_common.cpp` / `fbx_io.cpp` / `dae_io.cpp` / `step_io.cpp` / `usdz_io.cpp` / `vdb_io.cpp` | 五种新格式只读解析 + 公共底座（zlib / ZIP / XML / 三角化） |
| `ext_demo.fbx/.dae/.step/.usdz/.vdb` | 五种新格式回归夹具 |
| `model_manager.h/cpp` | 模型列表、简化/原始网格、并排、切换、导出网格收集 |
| `ui_panel.h/cpp` | ImGui 面板可选封装（关闭时为 no-op） |
| `third_party/imgui/` | vendored ImGui v1.90.9 + GLFW/OpenGL3 后端 + MIT 许可 |
| `mesh.h/cpp` | 网格结构（含 `col` / `uv` / `texId` / `textures`）、几何图元、STL/OBJ 读写、简化 |
| `texture_io.h/cpp` / `third_party/stb/` | 图片解码（PNG/JPEG/BMP/TGA 等，vendored stb_image v2.34）、独立贴图应用 |
| `case_builder.h/cpp` | 配置解析（含颜色）、轮廓开孔、5 种形状、分件生成 |
| `hud.h/cpp` / `file_dialog.h/cpp` | GDI 文字 HUD / Windows 原生文件对话框 |
| `slicer.h/cpp` | 3D 切片引擎：三角-平面求交、轮廓缝合/共线化简、外壳偏移、光栅填充、G-code/SVG/DXF，含 `slice_*` ini 解析 |
| `selftest.cpp` / `gui_capture.py` | 192 项无头自检（含 21 项切片专项 + 3 项蒙皮专项 + 20 项贴图专项）/ GUI 实拍脚本（含 `user_texture` 场景） |
| `demo_model.ply/.off/.glb/.gltf` | 同一模型的四种新格式演示文件 |
| `test_texture.obj/.mtl/.png` | OBJ `map_Kd` + glTF 外部贴图共用的四色棋盘测试资源 |
| `config*.ini` | 默认与示例配置（含 `config_colors.ini`） |
| `PROJECT_STATUS.md` / `HANDOVER.md` | 详细状态与本文 |
