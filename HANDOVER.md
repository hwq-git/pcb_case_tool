# PCB Case Tool — 接手文档

> **用途**：新分支 / 新会话的接手入口。读完本文再动手；完整历史、踩坑与文件索引见 [`PROJECT_STATUS.md`](PROJECT_STATUS.md)。
> **分支**：`main`，已快进合并 `dev/vdb-usd-mesh-opt`（USD 导出 + 网格处理改进 + `full_check.py`，206 项自检）；远端：`https://github.com/hwq-git/pcb_case_tool`（origin）。
> **最新发布**：2026-12-02，Release `v1.0.2`（硬件加速版 + 软件渲染版，含 USD 导出与网格处理改进）。
> **更新时间**：2026-12-02（USD 导出 + 网格简化/法线/补洞 + full_check.py 已并入 main，206 项自检；Release v1.0.2）。

---

## 1. 项目定位（已收敛，不是待办清单）

最终范围：**查看 3D 文件 + 给自己的 PCB 板建模外壳**。

曾经讨论过但已明确放弃，不要再作为待办提出：

- 动画 / 关键帧 / 时间轴 / 编辑器编辑态（选择、gizmo、撤销栈）/ 对标 Blender
- PBR、光追、阴影贴图、全屏后处理
- 迁回纯 C（现有 C++11 已跑通 OpenGL，复用 `blackhole_simulation` 的 `Vec3`/`Mat4`）
- **把 ImGui 当作唯一 UI**：vendored ImGui v1.90.9 是可选参数面板；`config.ini` + 快捷键方案始终保留，`-DPCB_ENABLE_IMGUI=OFF` 必须仍能完整工作

---

## 2. 当前功能快照（均已实测）

- **3D 查看**：STL / OBJ / PLY / OFF / glTF 2.0 / GLB / USDZ / USDA / USD 读写（.usd 限文本层）；FBX 7.x / DAE / STEP(STP) / VDB 只读，共 **12 种读取、9 种导出**。
- **glTF/GLB**：`byteStride` / `normalized` / `sparse` accessor，`TRIANGLES` / `TRIANGLE_STRIP` / `TRIANGLE_FAN`，基础色贴图，CPU 蒙皮静止姿态（不播动画）。
- **STEP B-rep**：AP203/214 实用子集——PLANE / 圆柱 / 圆锥参数面、PCURVE（LINE/CIRCLE/B 样条）、带孔端面三角化、圆柱孔壁按面网格生成；B 样条曲面 / NURBS 曲面仍不支持。
- **FBX / DAE / USD 元数据**：读取 FBX `GlobalSettings.UnitScaleFactor` / `UpAxis`、DAE `<unit meter>` / `<up_axis>`、USD `metersPerUnit` / `upAxis`，统一施加缩放与 Z/X-up→Y-up 转换；无元数据的旧文件保持原行为。
- **贴图**：OBJ+MTL `map_Kd`、glTF 基础色贴图（vendored stb_image）、独立图片与模型一起打开；V 方向按格式区分：glTF 不翻转，OBJ/Blender 翻转。
- **参数化外壳**：`config.ini` 控制板尺寸、安装孔、矩形/圆/椭圆/多边形开孔；5 种形状预设；底盒与顶盖分件导出。
- **颜色渲染**：OBJ 顶点色、MTL `Kd`、PLY/COFF 颜色、glTF `COLOR_0`/`baseColorFactor`；ini 配色 F5 生效；**C** 切换自带色与统一色。
- **ImGui 面板（可选）**：按 **I** 开关，编辑 shape/尺寸/颜色并「应用并重建」，「从 ini 重载」；不写回 ini。
- **3D 打印切片**：**L** 沿 Y 轴切片并叠加层轮廓预览，`,` / `.` 翻层，**F6** 重切；**P** G-code，**Shift+P** SVG，**Ctrl+Shift+P** DXF；切片用未简化原始网格。
- **交互**：左键转 / 右键平移 / 滚轮缩放；`F5` 重建、`O` 打开、`[ ]` 切换、`A` 全部、`S/E` 导出、`Shift+S/E` 分件、`Ctrl+S` 另存为、`C` 颜色、`W/B/K/G/R/H`、`I` ImGui、`L/F6/,/.` 切片、`P` 导出、`H` 帮助。
- **USD 导出**：`.usda` / `.usd` / `.usdz`；USDZ 为合规 Store ZIP、USDA 第一条目、数据 64 字节对齐；写出 UV 为 `primvars:st`。
- **网格处理**：保边界顶点聚类简化（不拉平安装孔）、角度加权重算法线 `computeNormalsAngleWeighted`、显式补洞 `fillMeshHoles`（默认不调用，避免填掉设计开孔）。
- **检测脚本**：`full_check.py` 跑 206 项自检 + 18 个 GUI 场景 + CPU/RSS/提交内存/句柄采样，产出 `test_reports/<时间戳>/report.md`。
- **HUD**：GDI 画中文到纹理 + 屏幕空间 quad；顶部信息条、底部消息历史。

---

## 3. Git / Release 状态

- 远端：`origin https://github.com/hwq-git/pcb_case_tool.git`，`main` 已推送到 `22bd51f`（含 USD 导出、网格处理、检测脚本与 v1.0.2 文档）。
- 最新 Release：**v1.0.2** — https://github.com/hwq-git/pcb_case_tool/releases/tag/v1.0.2（GPU 2.3 MB / Software 53.8 MB，含 USD 导出与网格处理改进，DLL 依赖完整）。
- 历史 Release：**v1.0.1** — https://github.com/hwq-git/pcb_case_tool/releases/tag/v1.0.1（仅依赖补全，不含 USD 导出）。
- 历史 Release：**v1.0.0** — https://github.com/hwq-git/pcb_case_tool/releases/tag/v1.0.0
  - `pcb_case_tool_gpu_v1.0.0.zip`（硬件加速版）：不附带 Mesa `opengl32.dll`，使用系统 OpenGL 3.3 Core。
  - `pcb_case_tool_software_v1.0.0.zip`（软件渲染版）：附带 Mesa `opengl32.dll`，强制 `GALLIUM_DRIVER=llvmpipe`，适合无独显 / 远程桌面 / 老核显。
  - 两个包均含 `pcb_case.exe`、`glew32.dll`、`glfw3.dll`、`zlib1.dll`、`config.ini`、`demo_model.glb`、`step_brep_m3.step`、`run.sh`、Windows 批处理与 `README.txt`。
- 本机无 `gh` CLI；Release 通过 GitHub REST API + Git 凭据（Git Credential Manager）创建。
- **推送坑**：默认 `git push` 走 schannel 会 TLS 握手失败；实测可用 `git -c http.version=HTTP/1.1 -c http.sslBackend=openssl push <带 token 的 URL> main`。推送后用 GitHub API 核验远端 SHA。
- `release/` 为本地打包目录，已加入 `.gitignore`；源码改动仍需提交并推送后再打新 Release。

---

## 4. 环境与一键复现

- 硬件：i3-2370M / 8GB / HD3000（硬件仅 OpenGL 3.1，靠 Mesa llvmpipe 提供 GL 3.3 Core）。
- 工具链：MSYS2 UCRT64 `/c/msys64/ucrt64`，GCC 16.2、CMake 4.5、Python 3.13；依赖 glfw3 / GLEW / OpenGL / zlib；ImGui、stb_image 为 vendored 源码。
- 中文字体：`C:/Windows/Fonts/simhei.ttf`，缺失时退回内置英文字形。

```bash
cd pcb_case_tool
./build_mingw.sh                   # 编译 + 206 项自检 + 复制 exe
./run.sh                           # 软件渲染启动（llvmpipe），必须走脚本
./run.sh config_colors.ini         # 彩色外壳演示
./run.sh demo_model.ply demo_model.glb
PCB_CAPTURE_FILES="D:/Backup/Downloads/M3.step" python gui_capture.py gui_shots_step step_front user_texture
python gui_capture.py gui_shots_slice slice slice_export slice_imgui
python full_check.py                   # 全功能 + 资源占用检测，产出 test_reports/<时间戳>/report.md
```

**五个硬性注意**：

1. **必须 `./run.sh` 启动**：直接双击 exe 可能走错误 OpenGL 后端而黑屏。硬件加速机器用 GPU 包里的 `run_gpu.bat` / 去掉 `GALLIUM_DRIVER` 的脚本。
2. **编译前关掉正在运行的 `pcb_case.exe`**：exe 被占用时复制失败，会一直跑旧版本。
3. `build_mingw.sh` 开头 `rm -rf build`：临时脚本放项目根目录，别放 build/。
4. 构建脚本在复制 exe 前跑 `selftest.exe`（**206 项**），失败即中断、exe 不更新——这是设计不是故障。
5. ImGui 后端**不能调用 `glfwSet*Callback`**（本机 `glfw3.dll` 会段错误）；事件从 `main.cpp` 回调显式转发给 `UiPanel::onKey/onChar/onMouse/onCursor/onScroll`。`UiPanel::init` 传 `GLFWwindow*`，不是 HWND。

---

## 5. 验证状态

- `./build_mingw.sh`：**206 / 206**；`-DPCB_ENABLE_IMGUI=OFF` 降级构建同样 **206 / 206**。
- STEP 专项：`step_brep_m3.step` 加载 21 个面，包围盒约 6.35 × 5.5 × 2.4 mm，体积约 46 mm³，孔壁三角形 980 个；断言覆盖孔壁存在性、非锥化、尺寸与通孔。
- GUI 实拍：`gui_shots_step/shot_user_texture.png`（斜视）与 `shot_step_front.png`（正视）均可见完整孔内壁；`gui_capture.py` 的 `step_front` 场景可复现正视角。
- 跨接缝圆锥面修复：`gui_shots_step_back/shot_user_texture.png`、`shot_step_front.png`、`shot_step_back.png`（新 `step_back` 场景）均无缺面；自检新增“外表面朝内三角形=0”断言。
- 其他实拍：`gui_shots_ext/`（五格式）、`gui_shots_texture*/`（贴图修复）、`gui_shots_skin/`（蒙皮）、`gui_shots_slice/`（切片）、`gui_shots_usd/`（导出 USDZ 回读）等。
- 综合检测：`full_check.py` 首跑结果见 `test_reports/20261202_154342/report.md`：自检 206/206、no-ImGui 206/206、GUI 18/18；三类负载峰值 RSS ≈113 MB，CPU 0.92–1.52 核（llvmpipe）。
- v1.0.2 发布包：GPU 2.3 MB / Software 53.8 MB，`objdump -p` 递归依赖扫描缺失为 0；`release/` 已在 `.gitignore`，不入库。
- 参考实现：IfcOpenShell 的 IFC 用 C++ `ifcparse` 解析，几何交给 OpenCascade C++ 的 BRepMesh；本项目未引入 OCCT，借鉴“按面独立网格化”思路处理圆柱孔壁。tinygltf 用于 glTF accessor/拓扑参考，assimp 用于 FBX/DAE/USD 单位与上轴参考。

---

## 6. 已知限制与工程债

- 开孔轮廓按竖直线截面取外包区间，**只适合凸轮廓**；凹多边形凹陷会被填平。圆/椭圆孔是正多边形近似，不引入 CSG。
- `keycap` 无圆角/碗形顶面；安装柱只有固定圆柱/圆环柱。
- 查看器**UI 不编辑导入网格**：无选择、无变换、无测量；`fillMeshHoles` / `computeNormalsAngleWeighted` 是无头 API，未做 UI 按钮且补洞默认不调用。
- 渲染为单方向光 Blinn-Phong；**不支持法线贴图 / 粗糙度 / 自发光 / 完整 MTL**。
- glTF 骨骼只还原静止姿态，不播动画；不读多场景；PLY 导出为 ASCII（载入支持 ASCII 与 binary_little_endian）。
- STEP 不读 B 样条曲面 / NURBS 曲面；FBX 不支持 6.x / 骨骼动画 / NURBS；USDZ 读取只认 USDA 文本层（.usd 仅支持文本层，二进制 crate 明确报错；写出支持 Store ZIP 合规包）；VDB 是体素立方体表面而非等值面，导出未实现（需完整 OpenVDB tree/level-set 编码，见 PROJECT_STATUS 3.21）；FBX/DAE/STEP/VDB 仍只读。
- HUD 依赖 `gdi32`，文件对话框依赖 `comdlg32`；ImGui 中文字体依赖 simhei.ttf。
- `MAX_TRIS` 是 `ModelManager` 构造参数（默认 40000），不再硬编码在 `main.cpp`。
- **切片是实用子集**：轮廓缝合依赖截面线段端点精确重合，自相交/非流形网格会得到错误轮廓；无回抽 / 多材料 / 支撑 / 速度分层 / 桥接；填充为单向光栅。G-code 是几何骨架，生产前请在专业切片软件核对。
- 文档与代码同步靠人工；无 CI。

---

## 7. 下一步建议（按性价比）

1. 切片填充优化：层间交替角度、轮廓/填充搭接、回抽与首层附加实心。
2. 凹轮廓支持：按 even-odd 多区间生成实心段（不要为此引入 CSG 库）。
3. glTF 扩展：读外部 `.bin` 的多 buffer、法线/粗糙度/自发光贴图。
4. ImGui 面板增加「保存当前参数到新 ini」按钮（当前只应用内存，不写回 ini）。
5. glTF 动画姿势（贴图已支持基础色；动画仍只还原静止姿态）。
6. 发布自动化：把 Release 打包/上传脚本化，避免手工复制 DLL。

**接手前必读**：`PROJECT_STATUS.md` 第 1 节（不要重启的方向）与第 5 节（踩过的坑）；几何改动后必须跑 `selftest` 的绕序与孔壁检查。

---

## 8. 关键文件

| 文件 | 作用 |
|---|---|
| `main.cpp` | 渲染循环、轨道相机、快捷键、事件转发 |
| `mesh_io.h/cpp` | 12 种读取 / 9 种写出统一分派、文件对话框过滤器 |
| `mesh_formats.h` / `ply_off_io.cpp` / `gltf_io.cpp` | PLY / OFF / glTF-GLB 读写；glTF sparse/拓扑/贴图/蒙皮 |
| `ext_formats.h` / `ext_common.cpp` / `fbx_io.cpp` / `dae_io.cpp` / `step_io.cpp` / `usdz_io.cpp` / `vdb_io.cpp` | 五种新格式（USD 可读写）+ 公共底座（zlib/ZIP 读写/CRC32/XML/耳切） |
| `ext_demo.*` / `step_brep_m3.step` | 格式回归夹具；后者为用户 M3 六角螺母原文件副本 |
| `model_manager.h/cpp` | 模型列表、简化/原始网格、并排、切换、导出收集 |
| `ui_panel.h/cpp` / `third_party/imgui/` | 可选 ImGui 面板（关闭时 no-op）+ vendored v1.90.9 |
| `mesh.h/cpp` / `texture_io.*` / `third_party/stb/` | 网格结构、几何图元、保边界简化 / 角度法线 / 补洞、图片解码与贴图应用 |
| `case_builder.h/cpp` | 配置解析、轮廓开孔、5 种形状、分件生成 |
| `hud.h/cpp` / `file_dialog.h/cpp` | GDI 文字 HUD / Windows 原生文件对话框 |
| `slicer.h/cpp` | 切片引擎、轮廓缝合/偏移、G-code/SVG/DXF |
| `selftest.cpp` / `gui_capture.py` / `full_check.py` | 206 项无头自检 / 18 场景 GUI 实拍（含 `step_back`）/ 全功能与资源检测报告 |
| `config*.ini` / `demo_model.*` / `test_texture.*` | 默认与示例配置、演示模型与贴图资源 |
| `release/` / `test_reports/` | 本地发布包与检测报告目录，均已 `.gitignore`，不入库 |
| `PROJECT_STATUS.md` / `HANDOVER.md` / `CHANGELOG.md` | 详细状态、本文、变更说明 |
