# 变更说明 — dev/next-stage（2026-11-27）

> **分支**：`dev/next-stage`　**功能提交**：`ab440cf`　**文档修正**：`946feb5`
> **基线**：`c0821b6`（颜色渲染 + 交接文档）
> **适用对象**：接手本项目的同学 / 需要同步进度的团队成员
> **配套文档**：[`README.md`](README.md) 用法、[`TUTORIAL.md`](TUTORIAL.md) 教程、[`PROJECT_STATUS.md`](PROJECT_STATUS.md) 完整状态与全量踩坑表、[`HANDOVER.md`](HANDOVER.md) 接手入口

---

## 0. 一句话摘要

给工具加了**可选的 ImGui 参数面板**（按 `I` 开关，旧 ini + 快捷键方案完整保留）、把 `main.cpp` 拆成独立模块、并把可查看/导出的 3D 格式从 2 种扩展到 **6 种**（STL / OBJ / PLY / OFF / glTF / GLB）。自检从 97 项扩到 121 项，全通过。

**兼容性提示**：无破坏性变更。旧配置文件、快捷键、命令行参数、拖放行为全部照旧；ImGui 可一键关闭，关闭后与改动前行为一致。

---

## 1. 变更一览

| # | 变更 | 影响面 | 对应的新文件 |
|---|---|---|---|
| 1 | 可选 ImGui 参数面板 | 新增交互入口（按 `I`），不改旧流程 | `ui_panel.h/cpp`、`third_party/imgui/` |
| 2 | `main.cpp` 分层 | 内部重构，行为不变 | `mesh_io.*`、`model_manager.*`、`ply_off_io.cpp`、`gltf_io.cpp` |
| 3 | 新增 4 种 3D 格式（共 6 种） | 打开/拖放/另存为/命令行均支持 | `mesh_formats.h`、`ply_off_io.cpp`、`gltf_io.cpp` |
| 4 | 演示模型与实拍 | 新增 4 个格式演示文件 + 3 张截图 | `demo_model.*`、`gui_shots_new/` |

统计：42 个文件变更，约 +53,300 / −206 行（其中约 5 万行是 vendored 的 ImGui 源码）。

---

## 2. 变更详情

### 2.1 可选 ImGui 参数面板

- 按 **`I`** 打开 / 关闭面板（面板内输入文字时 `I` 不会被快捷键抢走）。
- 面板内可直接编辑 shape、尺寸、颜色，点「应用并重建」立即生效；「从 ini 重载」回到配置文件；下拉选择当前模型与导出格式。
- **面板不写回 ini**——改参数只作用于内存，重启/按 F5 仍以 `config.ini` 为准。这是刻意设计，避免意外覆盖用户配置。
- 中文正常显示（字体 `C:/Windows/Fonts/simhei.ttf`，缺失时退回内置英文字形）。
- 替代方案**完整保留**：`config.ini` + `F5` 热重载 + 全套快捷键照旧。

### 2.2 新增 ImGui 源码依赖（vendored）

MSYS2 UCRT64 没有独立的 ImGui 包，因此直接 vendored 官方源码，不引入系统级依赖：

| 项 | 值 |
|---|---|
| 版本 | 上游 ImGui **v1.90.9**（tag `v1.90.9`，官方仓库 ocornut/imgui） |
| 许可 | **MIT**（`third_party/imgui/LICENSE.txt` 随源码保留） |
| 存放位置 | `third_party/imgui/` |
| 源码规模 | 核心 + GLFW/OpenGL3 后端，约 2 MB / 5.3 万行 |

纳入编译的源文件（`CMakeLists.txt` 中的 `IMGUI_SOURCES`）：

```
imgui.cpp  imgui_draw.cpp  imgui_tables.cpp  imgui_widgets.cpp
backends/imgui_impl_glfw.cpp  backends/imgui_impl_opengl3.cpp
```

随源码保留但未单独编译的头文件：`imgui.h`、`imgui_internal.h`、`imconfig.h`、`imstb_rectpack.h`、`imstb_textedit.h`、`imstb_truetype.h`、`backends/imgui_impl_glfw.h`、`backends/imgui_impl_opengl3.h`、`backends/imgui_impl_opengl3_loader.h`。

**构建开关**：

```bash
cmake -S . -B build -DPCB_ENABLE_IMGUI=ON    # 默认，启用面板
cmake -S . -B build -DPCB_ENABLE_IMGUI=OFF   # 完全移除面板，回到 ini + 快捷键方案
```

关闭时 `ui_panel.cpp` 走无副作用的 no-op 实现，ImGui 源码不参与编译；该降级构建已验证：121 项自检全过、exe 可正常启动。第三方源码编译时统一加 `-w`，不跟随项目的 `-Wall -Wextra`。

### 2.3 `main.cpp` 分层

把原先混在 `main.cpp` 的加载 / 导出 / 模型管理拆成独立模块，`main.cpp` 只保留渲染循环、轨道相机、交互与事件转发：

| 新模块 | 职责 |
|---|---|
| `mesh_io.h/cpp` | 6 种格式的统一读写分派、文件对话框过滤器文本生成 |
| `mesh_formats.h` | 新格式收发接口声明 |
| `ply_off_io.cpp` | PLY / OFF / COFF / NOFF 读写 |
| `gltf_io.cpp` | glTF 2.0 / GLB 读写（内嵌极简 JSON 解析 + base64） |
| `model_manager.h/cpp` | 模型列表、简化显示 / 原始导出、并排摆放、切换、导出网格收集 |
| `ui_panel.h/cpp` | ImGui 面板封装（关闭时为 no-op） |

`MAX_TRIS`（默认 40000）不再是 `main.cpp` 的硬编码常量，改为 `ModelManager` 的构造参数。

### 2.4 3D 格式支持：2 → 6 种

| 格式 | 读取 | 导出 | 颜色 |
|---|---|---|---|
| STL | 二进制 / ASCII | 二进制 | 无 |
| OBJ | `v/vt/vn`、四边形三角化、负索引、BOM/CRLF | 有 | 顶点色 / MTL `Kd` |
| PLY | ASCII + `binary_little_endian`（list 计数/索引类型可配置） | ASCII | uchar RGB |
| OFF | OFF / COFF / NOFF | COFF | COFF 保留颜色 |
| glTF 2.0 | `.gltf`（data URI）/ 同目录 `.bin`；`POSITION/NORMAL/COLOR_0/indices`、节点 matrix/TRS | `.gltf`（内嵌 data URI） | `COLOR_0` / `baseColorFactor` |
| GLB | 完整 GLB 容器 | 完整 GLB | 同 glTF |

边界：glTF 读取只处理三角形列表（mode=4），不读贴图 / 骨骼 / 多场景；PLY 导出为 ASCII。**不引入 CSG 或第三方几何库**，开孔仍用轮廓条带化。

新增演示文件 `demo_model.ply` / `.off` / `.glb` / `.gltf`（同一钻石模型），可直接 `./run.sh demo_model.ply demo_model.glb ...` 并排打开。

### 2.5 文件对话框 / 命令行 / 实拍

- 打开与另存为的过滤器由 `mesh_io.cpp` 统一生成，覆盖全部 6 种格式；无扩展名时按所选过滤器自动补后缀。
- 命令行参数与拖放不再只认 `.stl` / `.obj`，统一走格式分派层。
- 新增实拍：`gui_shots_new/shot_imgui.png`（中文面板）、`shot_imgui_closed.png`（`I` 键关闭）、`shot_formats.png`（4 个新格式模型并排）。

---

## 3. 验证结果

| 项 | 结果 |
|---|---|
| `./build_mingw.sh` 编译（默认含 ImGui） | 通过 |
| 无头自检 `selftest.exe` | **121 / 121 通过**（原 97 + 新格式/模型管理 24） |
| `-DPCB_ENABLE_IMGUI=OFF` 降级构建 | 通过；121 自检全过；exe 正常启动 |
| GUI 实拍 | 面板中文可读、`I` 可开关、四格式并排加载（状态栏「32 → 32 三角形；2 个含颜色」） |

---

## 4. 踩过的坑（本轮新增，接手/评审时留意）

| 现象 | 根因 | 修复 |
|---|---|---|
| ImGui 初始化时程序段错误 | 本机 `glfw3.dll` 与后端自动安装回调（`ImGui_ImplGlfw_InstallCallbacks`）路径不兼容 | `install_callbacks=false`，由 `main.cpp` 的 GLFW 回调显式转发 `onKey/onChar/onMouse/onCursor/onScroll` 给 `UiPanel` |
| ImGui 初始化断言 `PrevWndProc != nullptr` | 把 `glfwGetWin32Window()` 得到的 HWND 当成 `GLFWwindow*` 传给 `UiPanel::init` | 传 `GLFWwindow*` 本身，后端自行取 HWND |
| 面板打开后按 `I` 关不掉 | 键盘事件被 ImGui 捕获，快捷键判断把 `I` 吞了 | `keyCB` 在面板未捕获文本输入时优先处理 `I`，其余快捷键逻辑不变 |
| PLY 载入报「面索引类型无法识别」 | 头部 `property list uchar int vertex_indices` 解析时把 `uchar` 当属性名、`int` 当计数类型 | `t=="list"` 时 count 类型是下一 token，再下一 token 才是索引类型 |
| glTF data URI 载入报 JSON 解析失败（位置在 `"bufferViews"` 前） | `saveGLTF` 替换 buffers 对象时多写了一个 `]` | 替换到 `}` 为止，保留原有的 `]` 关闭数组 |
| 小模型「简化阈值」测试失败 | `simplifyMesh` 最小体素网格为 8，低面数模型聚类后不会降面 | 自检改用生成的椭球（>20 面）验证「显示简化 / 导出原始」分离 |
| CMake 构建找不到源文件 / `saveOFF` 签名不一致 | 分层初期 CMake 源文件列表与接口声明不同步 | 统一到 `mesh_formats.h` 声明、`ply_off_io.cpp` 实现，CMake `CORE_SOURCES` 对齐 |

**关键历史坑**（完整 21 条见 `PROJECT_STATUS.md` 第 5 节）：中文路径必须走宽字符 IO；程序必须 `./run.sh` 启动（Mesa 走 ZINK/Vulkan 会黑屏，需 `GALLIUM_DRIVER=llvmpipe`）；手写几何的绕序必须与声明法线一致否则被 `GL_CULL_FACE` 剔除；HUD 的屏幕空间 quad 绘制时要关 `GL_CULL_FACE`。

**排查方法**：路径问题用对照实验（同一文件中文路径失败 / 英文路径成功 → 与解析器无关）；几何绕序问题用无头自检遍历三角形比对 `cross(b-a,c-a)` 与顶点法线，比肉眼看截图可靠。

---

## 5. 团队接手须知

**拉取后**：

```bash
cd pcb_case_tool
./build_mingw.sh                                    # 编译 + 自动跑 121 项自检 + 复制 exe
./run.sh demo_model.ply demo_model.glb              # 启动并查看新格式（必须走 run.sh）
python gui_capture.py gui_shots_new imgui formats   # 复现实拍
```

**注意**：

1. 编译前先关掉正在运行的 `pcb_case.exe`，否则 exe 被占用、复制失败、一直跑旧版本。
2. `build_mingw.sh` 开头会 `rm -rf build`；临时脚本放项目根目录，别放 `build/`。
3. 构建脚本在复制 exe 前跑 `selftest.exe`，失败即中断——这是设计不是故障。
4. 改几何后必须跑 `selftest` 的绕序检查；改格式 IO 后补回读断言。

**已定方向，不要重启**：动画/关键帧/编辑器编辑态/对标 Blender、PBR/光追、迁回纯 C、把 ImGui 当唯一 UI、为开孔引入 CSG 库——均已明确放弃或折中，详见 `PROJECT_STATUS.md` 第 1 节。

**可继续的方向**：凹轮廓开孔（even-odd 多区间，不引 CSG）、ImGui 面板「导出当前参数为新 ini」、`O` 键选择与另存为补实拍、glTF 外部 `.bin` 多 buffer 与贴图。
