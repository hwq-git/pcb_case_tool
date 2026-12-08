# PCB Case Tool

一个**便携、轻量、面向产线老电脑的 3D 查看器**：解压即用、免安装、零系统依赖，在无独显的老机器上也能稳定流畅运行。

- **给谁用**：产线 / 车间 / 办公的老电脑，直接查看 3D 模型与 PCB 外壳，无需装 CAD 软件或重型运行时。
- **为什么稳**：无外部依赖、单文件绿色运行，硬件弱时自动走 Mesa llvmpipe 软件渲染（在 i3-2370M + Intel HD 3000 上实测流畅）。
- **能做什么**：查看 3D 文件（12 种格式）+ 参数化建模并导出用于 3D 打印。

## 定位

| 特性 | 说明 |
|---|---|
| **便携** | 单目录绿色包，解压即用；依赖已全部随包提供，**无需安装 MSYS2 / 任何运行时** |
| **轻量** | 硬件加速版仅 ~2.5 MB，软件渲染版 ~55 MB（内含完整 Mesa 渲染链） |
| **低配可跑** | 无独显 / 远程桌面 / 老核显（OpenGL 3.1 及以下）时，软件渲染版自动用 llvmpipe 兜底 |
| **跨平台** | Windows / Linux / macOS 均可编译运行；文字渲染与文件对话框用 vendored 单文件库，不依赖系统 GUI 组件 |
| **稳定** | 244 项无头回归自检每次构建自动跑，失败即中断；Linux 编译由 CI（ubuntu-latest）持续验证 |

## 功能一览

- **查看 3D 文件**：读取支持 12 种格式 **STL / OBJ / PLY / OFF / glTF(.gltf) / GLB / FBX / DAE / STEP(STP) / USDZ / USDA / USD / VDB**（共 14 个扩展名；FBX / DAE / STEP / VDB 只读导入）；导出支持 9 种 STL / OBJ / PLY / OFF / glTF / GLB / USDA / USD / USDZ。查看时可显示 glTF 与 OBJ+MTL 的**基础色贴图**，也可把图片文件与模型一起打开作为贴图。
- **参数化建模**：内置 5 种形状预设——矩形 PCB 外壳、球体、椭球体、键盘按钮、带开孔平板（笔记本 A/B/C/D 面）。
- **窗口内状态栏**：不开控制台也能看到加载结果、报错和导出结果（按 **H** 看窗口内帮助）。
- **开孔**：侧壁与平板支持矩形 / 圆形 / 椭圆 / 凸或星形简单多边形开孔，不依赖 CSG 库。
- **多文件**：支持多文件拖放并排查看、单个/全部切换、整体或分件导出、另存为自定义文件名。
- **颜色 / 贴图**：OBJ 顶点色与 MTL `Kd` 材质色直接显示；glTF `baseColorTexture`、OBJ+MTL `map_Kd` 与随模型打开的图片显示为基础色贴图。
- **ImGui 参数面板（可选）**：按 **I** 打开直接改参数；`config.ini` + 快捷键方案始终保留，编译时 `-DPCB_ENABLE_IMGUI=OFF` 可移除。
- **3D 打印切片**：按 **L** 切出层轮廓叠加预览，**P** 导出 FDM G-code（外轮廓 + 光栅填充 + 顶底实心 + 挤出量），Shift+P / Ctrl+Shift+P 导出 SVG / DXF 叠层轮廓。

## 下载

**现成下载（免安装，解压即用）**：[GitHub Releases](https://github.com/hwq-git/pcb_case_tool/releases) 按平台与渲染方式提供多个包：

| 平台 | 包 | 适用场景 |
|---|---|---|
| **Windows** | 硬件加速版（GPU） | 有独显或新核显，走系统 OpenGL 3.3 Core |
| **Windows** | 软件渲染版（Software） | 无独显 / 远程桌面 / 老机器，内置 Mesa llvmpipe |
| **Windows** | 极简版（Lite） | 最老的机器：软件渲染 + 去掉 ImGui 面板，内存/启动开销最小 |
| **Linux** | 单包（x86_64） | 走系统 Mesa，自动选择硬件加速或 llvmpipe 软渲染 |

> 老电脑无独显时，优先用 **Windows 软件渲染版**——它自带完整 Mesa 渲染链，不用装任何东西。
> 极简版（Lite）省的是内存与启动开销（exe 从 5.4MB 降到 1.6MB、少加载 ImGui），**zip 体积几乎不变**（软渲染的 Mesa 库才是大头）；I 键参数面板不可用，ini + 快捷键方案照常。

## 快速开始

### Windows（免安装）

下载对应 zip 解压后，双击 `run_gpu.bat`（硬件加速版）或 `run_software.bat`（软件渲染版 / 极简版）即可。
不建议直接双击 `pcb_case.exe`：可能选中错误的 OpenGL 后端导致黑屏。
每个包都带 `diag.bat`，双击可诊断本机 OpenGL 能力、判断该用哪个包。

### 从源码编译

```bash
# Windows（MSYS2 UCRT64；编译会自动跑无头回归自检）
./build_mingw.sh

# 运行（llvmpipe 软件渲染，必须走这个脚本）
./run.sh

# 带配置文件启动（内置多种示例）
./run.sh config_sphere.ini
./run.sh config_round_cutout.ini

# 直接打开 3D 模型，可一次给多个（路径含中文/空格时用引号）
./run.sh "D:/模型/悟空.obj"
./run.sh a.stl b.obj model.ply

# 不编译 ImGui 面板（ini + 快捷键方案不受影响）
cmake -S . -B build_noimgui -G "MinGW Makefiles" -DPCB_ENABLE_IMGUI=OFF
cmake --build build_noimgui -j4
```

**Linux / macOS 编译**（依赖 glfw3 / glew / zlib / OpenGL，无其它系统库）：

```bash
# Debian/Ubuntu
sudo apt-get install -y g++ cmake ninja-build libglfw3-dev libglew-dev zlib1g-dev libgl1-mesa-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/pcb_case          # 直接运行（无需 run.sh，GL 环境由系统提供）
./build/selftest          # 无头自检
```

## 操作

| 按键 | 功能 |
|---|---|
| 左键拖拽 / 右键拖拽 / 滚轮 | 旋转 / 平移 / 缩放 |
| **F5** | 重载配置并重建外壳（同时回到建模模式） |
| **O** | 打开文件对话框（可多选 12 类模型格式 / 14 个扩展名与图片；图片作为贴图） |
| **拖放文件** | 把一个或多个 3D 模型（可搭配图片）拖进窗口，多个模型自动并排 |
| **[** / **]** | 多文件查看时切换上一个 / 下一个模型 |
| **A** | 显示全部已加载模型 |
| **S** / **E** | 快速导出 STL / OBJ；查看模式下导出**未简化的导入模型** |
| **Shift+S** / **Shift+E** | 分件导出 `case_bottom` + `case_lid`（STL / OBJ） |
| **Ctrl+S** | 另存为：自选文件名与 `.stl` / `.obj` / `.ply` / `.off` / `.glb` / `.gltf` |
| **I** | 打开 / 关闭 ImGui 参数面板（未编译时无效果） |
| **C** | 顶点颜色开关：开=用 OBJ 顶点色 / MTL 材质色，关=统一颜色 |
| W / B / K / G / R | 线框 / PCB 板 / 元件占位盒 / 地面网格 / 重置相机 |
| **L** | 3D 切片：首次自动生成并叠加轮廓预览，再按开关预览 |
| **F6** | 用当前参数重新切片 |
| **,** / **.** | 切片上一层 / 下一层 |
| **P** | 导出切片 `slice_output.gcode`（FDM 打印） |
| **Shift+P** / **Ctrl+Shift+P** | 导出切片 `slice_output.svg` / `slice_output.dxf`（叠层轮廓） |
| **H** | 显示或隐藏窗口内帮助面板 |

默认导出文件名：建模模式 `case_output.*`，查看模式 `model_export.*`；分件固定 `case_bottom.*` / `case_lid.*`；切片输出固定 `slice_output.*`。

## 3D 打印切片

沿模型 **Y 轴**（即高度）按层高切开，轮廓环在 3D 视图里叠加成「虚拟切片」，可直接检查开孔、安装柱在某一层是否正确。切片默认参数：层高 0.20 mm、线宽 0.40 mm、外壳 2 圈、填充密度 20%、填充角 45°、顶底实心 3 层、耗材 1.75 mm、喷头 200 °C / 热床 60 °C、G-code 中 XY 居中。

- **工作流**：按 **L** 自动切片并停在第 1/2 层附近 → 用 `,` / `.` 翻层检查 → 改 `config.ini` 的 `slice_*` 参数后按 **F5** 重读，或按 **I** 在 ImGui 面板调参并点「应用参数并重新切片」→ 按 **P** 导出 G-code 送切片机/打印机。
- **坐标约定**：模型 Y → 打印机 Z，模型 X/Z → 打印机 X/Y；G-code 用毫米、绝对挤出（M82）、显式回零（G28），层间有 `;LAYER:n` 标记，结束有 M84。
- **三种输出**：G-code（主输出，含外壳偏移 + 光栅填充 + 顶底实心 + 挤出量 E）、SVG（每层一个 `<g id="layer-N">`）、DXF（AC1015 LWPOLYLINE 图层）。SVG/DXF 是尽力实现，失败只报错、不影响 G-code。
- **精度**：切片始终用未简化的原始网格；导入超 4 万面时简化只影响显示。配置文件里 `slice_*` 参数全部注释掉即用默认值。

## 典型工作流

1. 用文本编辑器打开 `config.ini`，填入 PCB 尺寸、安装孔、侧面开孔位置（单位 mm）。
2. 运行查看器，按 **F5** 重建，检查外壳是否包住板子、开孔位置对不对（底部消息栏会显示结果）。
3. 满意后按 **S** 导出 `case_output.stl`；要分开打印顶盖和底盒就按 **Shift+S**。
4. 想换文件名或导出 OBJ，按 **Ctrl+S** 在对话框里输入 `my_case.obj` 即可。

## ImGui 参数面板（可选）

按 **I** 打开面板，可改 `shape`、板尺寸、壁厚、安装柱、各形状参数与 5 种颜色，点「应用并重建」立即生效；
「从 ini 重载」丢弃面板改动，重新读取配置文件。面板里还能选择已加载模型、切换单件/全部、选择格式导出。
面板顶部的「3D 打印切片」区可改层高、线宽、外壳圈数、填充密度/角度、顶底实心层、XY 居中，点「应用参数并重新切片」立即重切；
下方可拖动滑块翻预览层，并有 G-code / SVG / DXF 三个导出按钮。

- **替代方案始终保留**：不点面板也能照旧「改 ini → F5」；面板不会写回 ini。
- **可关闭**：CMake 选项 `-DPCB_ENABLE_IMGUI=OFF` 会在编译时移除面板，`ui_panel.cpp` 的接口变成无副作用的空实现，快捷键一切照常。
- **实现**：vendored 官方 ImGui v1.90.9（`third_party/imgui/`，MIT License），GLFW + OpenGL3 后端；为避免本机 `glfw3.dll` 的回调安装崩溃，事件由 `main.cpp` 显式转发。中文字体按平台自动探测（Windows `simhei.ttf` / Linux 文泉驿·Noto / macOS PingFang），缺字体时退回 ImGui 内置字形。

## config.ini 说明

```ini
# 板子
board_width      = 50.0     # PCB 宽度
board_depth      = 30.0     # PCB 深度
board_thickness  = 1.6      # 板厚
component_height = 15.0     # 最高元件距板顶的高度
clearance        = 0.8      # 板边到内壁的间隙

# 外壳
wall             = 2.0      # 壁厚
floor            = 2.0      # 底厚
lid              = 2.0      # 顶盖厚
lid_enabled      = 1        # 是否生成顶盖
posts_enabled    = 1        # 是否生成安装柱
post_outer_r     = 3.0      # 安装柱外半径
post_hole_r      = 1.0      # 安装柱螺丝孔半径
segments         = 32       # 圆/椭圆开孔默认段数（6~96）

# 安装孔（相对板中心的 x, z, 孔径）
hole = -22, -12, 3.2
hole =  22, -12, 3.2

# 侧壁开孔：面, u中心, 宽度, 底高, 高度
# 面: 0=前(+z) 1=后(-z) 2=左(-x) 3=右(+x)
# u: front/back 用 x 坐标，left/right 用 z 坐标
cutout = 0, -15, 12, 4, 7   # 前面 USB 口（矩形）
```

轮廓开孔（新增）：

```ini
round_cutout   = 0, -14, 10, 5, 32       # 面,u中心,高度中心,半径[,段数]
ellipse_cutout = 1,   0, 10, 12, 4, 32   # 面,u,高度,水平半径,垂直半径[,段数]
poly_cutout    = 3, -10,5, 10,5, 0,15    # 面, u1,高度1, u2,高度2, ...（三角孔）

round_slot     = -55, 0, 22, 32          # 平板：中心x,中心z,半径[,段数]
ellipse_slot   = 0, 0, 40, 15, 32        # 平板：x,z,x半径,z半径[,段数]
poly_slot      = 40,-30, 70,-30, 85,0, 70,30, 40,30, 25,0   # 六边形孔
slot           = 0, 50, 60, 12           # 平板矩形槽（旧语法，继续支持）
```

连接器开口库（按标准面板尺寸生成，自动加装配余量）：

```ini
connector_tol = 0.2                     # 单边余量，默认 0.2mm
connector = usb_c, front, 0, 6.0        # 型号, 面, u中心, 距盒底高度
# 可用型号: usb_c / usb_a / micro_usb / mini_usb / hdmi / rj45 / dc5521 / db9
```

型号未知或开口超出墙面会直接报错（不会悄悄少一个洞）。

颜色配置（可选，F5 生效；`r,g,b` 可写 0..1 或 0..255）：

```ini
case_color    = #7B61FF      # 外壳
board_color   = #16A34A      # PCB 板
keepout_color = #F59E0B      # 元件占位盒
model_color   = #38BDF8      # 导入模型（模型自带颜色时以模型为准）
grid_color    = #3F3F52      # 地面网格
```

完整示例见 `config_round_cutout.ini` / `config_round_slot.ini` / `config_colors.ini`，参数详解见 **TUTORIAL.md**。

导入模型的导出一致性（可选）：

```ini
export_original_coords = 1   # 1=导出保留文件原始坐标；0（默认）=XZ 居中、底面贴地、多件并排
```

默认会整理坐标以便查看，因此导出结果与 CAD 原文件可能不是同一坐标系；需要原样回写时打开此开关（只影响之后加载的模型）。

坐标系：板子中心为原点，X 向右、Z 向前、Y 向上。所有尺寸单位 mm，导出的 STL 无需缩放。

## 形状预设

| shape | 含义 | 示例配置 |
|---|---|---|
| `box`（默认） | 矩形 PCB 外壳 | `config.ini`、`config_round_cutout.ini` |
| `sphere` | 球体 | `config_sphere.ini` |
| `ellipsoid` | 椭球体 | `config_ellipsoid.ini` |
| `keycap` | 键盘按钮（四棱台） | `config_keycap.ini` |
| `plate` | 带开孔的平板 | `config_laptop_a/b/c/d.ini`、`config_round_slot.ini` |

## 颜色渲染

- **导入模型**：读取 OBJ 的 `v x y z r g b` 顶点色（0..1 或 0..255 自动判别）；若没有顶点色，则读取同目录 `.mtl` 中 `usemtl` 对应的 `Kd`。按 **C** 可在「模型颜色」和 ini 统一颜色之间切换。
- **自建几何**：五种形状、PCB 板、占位盒、地面网格的颜色来自 ini（见上节）；未配置时用程序默认配色。
- **导出**：OBJ 会把颜色写成 `v x y z r g b` 扩展语法，本工具回读无损；STL 格式不携带颜色。
- **演示**：`./run.sh config_colors.ini`（彩色外壳），或把 `test_color_model.obj`（MTL 材质色）、`test_vertex_color.obj`（顶点色）拖进窗口。

## 3D 格式支持

| 格式 | 载入 | 导出 | 说明 |
|---|---|---|---|
| STL | 二进制 + ASCII | 二进制 | 无颜色 |
| OBJ | `v/vt/vn`、负索引、BOM/CRLF | `v` / `vn` / `f`，含顶点色扩展 | MTL 只读 `Kd` |
| PLY | ASCII + binary_little_endian | ASCII | 颜色写 `uchar red/green/blue`，多边形按 fan 三角化 |
| OFF | OFF / COFF / NOFF | OFF / COFF | COFF 保留颜色 |
| glTF 2.0 | `.gltf`（data URI 或同目录 `.bin`） | 内嵌 base64 buffer | 读 POSITION/NORMAL/COLOR_0/索引（含 sparse）、节点 matrix/TRS、TRIANGLES/STRIP/FAN |
| GLB | glTF 2.0 二进制容器 | 完整 GLB 容器 | 同上，文件更小 |
| FBX | 7.x 二进制 + ASCII 静态网格 | — | 读 Geometry / 多边形 / UV / 顶点色 / 简单 Model 变换 / GlobalSettings 单位与上轴；不支持 6.x、骨骼动画 |
| DAE | COLLADA 1.4/1.5 三角形 / 多边形 | — | 读 source / accessor / 节点变换 / `map_Kd` 颜色与贴图 / `<unit>` 与 `up_axis` |
| STEP / STP | AP203/214 B-rep 实用子集 | — | PLANE / 圆柱 / 圆锥 / 球面 / 环面 + **B 样条曲面（含 NURBS 权重）** + 带孔面三角化；边曲线两条路径（优先 PCURVE，缺失时直接采样三维 LINE / CIRCLE / B 样条）；读全局单位换算 mm（SI 前缀 + 英制 `CONVERSION_BASED_UNIT`，英制优先）；装配按 NAUO 判父子后应用 `ITEM_DEFINED_TRANSFORMATION`，同零件多实例逐个展开 |
| USDZ / USDA / USD | ZIP 内的 USDA 文本层；裸 `.usda` 与文本 `.usd` 也可 | USDA / USD / USDZ | 读 Mesh points / faceVertexIndices / UV / 变换 / `metersPerUnit` 与 `upAxis`；USDC 二进制 crate 明确报错 |
| VDB | OpenVDB 二进制 FloatGrid | — | 体素表面按立方体输出（跳过内部面）；不做 marching cubes，blosc 不支持 |

`demo_model.ply/.off/.glb/.gltf` 是同一钻石模型的四份演示文件，可直接拖放或用 `python gui_capture.py gui_shots_new formats` 实拍。
`ext_demo.fbx/.dae/.step/.usdz/.vdb` 是五种新格式的回归夹具（同一 1×1 平面或一小段体素），可用 `python gui_capture.py gui_shots_ext user_texture` + `PCB_CAPTURE_FILES` 复现实拍。
`step_bspline.step` 是 B 样条曲面夹具：同一块 10×10 方片分别用 SolidWorks 的简单实体（13 参数）与 AP214 的复杂实体（度数 / 节点 / 权重分三块）写，两种写法都必须导入成功。
glTF 读取是实用子集：处理 TRIANGLES / TRIANGLE_STRIP / TRIANGLE_FAN，支持 accessor sparse 覆盖、基础色贴图与蒙皮静止姿态，不支持法线贴图 / 骨骼动画 / 多场景选择。扩展格式中 USDZ / USDA / USD **可读写**（USDC 二进制 crate 仍不支持），FBX / DAE / STEP / VDB 只读；能力边界见上表。STEP 里仍然不认识的曲面（`BEZIER_SURFACE` 等）会统计丢面数并在状态栏与 HUD 用黄字提示，不再静默缺块；装配体的零件位姿按 `ITEM_DEFINED_TRANSFORMATION` 的子→父变换（`P1·P2⁻¹`）实际应用，同一零件被多次装配时逐个实例展开，缺 NAUO 时提示方向为推断、`MAPPED_ITEM` 与未支持算子也会明确提示。以上已在真实 SolidWorks 2019 装配体（英寸、全程无 PCURVE、6 个铆钉实例）上核对：10 个装配变换与文件中的坐标原点逐个相等，8 英寸 = 203.20mm。VDB 导出暂未实现（需完整 OpenVDB tree/level-set 编码）。

## 预览

| 窗口内状态栏 | 侧壁圆/三角孔 | 平板圆/六边形孔 | 颜色渲染 |
|---|---|---|---|
| ![状态栏](preview_status_bar.png) | ![侧壁轮廓孔](preview_round_cutout.png) | ![平板轮廓孔](preview_round_slot.png) | ![MTL 材质色](preview_color.png) |

## 实现要点

- **轮廓条带化开孔**：把每个开孔轮廓按顶点 u 坐标切成竖条，条内孔上下边界是直线段，据此生成带斜面的六面体墙段。圆孔得到的是多边形棱柱孔壁（不是阶梯），全程零外部几何依赖。
- **窗口内 HUD**：stb_truetype（vendored）跨平台光栅化中文文字，整块上传为 OpenGL 纹理，用屏幕空间 quad 叠加；不引入字体文件或 UI 库，Windows / Linux / macOS 通用。
- **分件生成**：`buildCaseParts()` 分别产出底盒与顶盖，整体导出就是二者合并。
- **分层**：`main.cpp` 只留渲染循环与交互；加载/导出分派在 `mesh_io.cpp`，新格式在 `ply_off_io.cpp` / `gltf_io.cpp` / `ext_common.cpp` + `fbx_io.cpp` / `dae_io.cpp` / `step_io.cpp` / `usdz_io.cpp` / `vdb_io.cpp`，模型列表、简化、排布、导出网格收集在 `model_manager.cpp`，全部无头可测。
- **索引网格**：统一的顶点/法线/可选颜色 + 三角形索引；STL、OBJ、PLY、OFF、glTF/GLB 各自解析后归一到同一结构。颜色作为 location=2 的顶点属性进入同一个 Blinn-Phong 着色器。
- **大模型自动简化**：超 4 万面用顶点聚类简化**仅用于显示**；导出导入模型时写回的是未简化的原始网格。

## 回归自检与实拍

```bash
./build/selftest.exe              # 无头回归自检：配置、绕序、开孔、格式回读、USD/STEP/FBX 边界、颜色、切片、蒙皮、贴图、网格处理
python gui_capture.py gui_shots   # 启动窗口、模拟按键/多文件拖放/另存为，逐场景截 PNG
python gui_capture.py gui_shots_new imgui formats  # ImGui 面板开关 + 四种新格式并排加载
python full_check.py                  # 全功能 + 资源占用检测，产出 test_reports/<时间戳>/report.md
python full_check.py --quick          # 跳过 GUI 场景，只跑自检 + 资源采样
python tools/fetch_real_samples.py    # 下载真实 SolidWorks 装配体样本（不入库，自检据此跑 5 条真实文件断言）
PCB_CAPTURE_WAIT=7 PCB_CAPTURE_FILES=sw_wobble.step python gui_capture.py gui_shots_real step_front  # 真实装配体实拍
```

`build_mingw.sh` 每次编译都会自动跑 `selftest`，失败即中断构建。`full_check.py` 仅用 Python 标准库 + Windows API，采样 CPU/RSS/提交内存/句柄，自动归档 18 个 GUI 场景截图与原始日志。**打开大模型（约 2 万面以上）实拍时用 `PCB_CAPTURE_WAIT` 把首帧等待从默认 2 秒调大**，否则 llvmpipe 还没画完就截，得到的是空白窗口。

## 已知限制

- 圆/椭圆孔是**正多边形近似**：`segments` 越大越圆滑，但不是数学意义上的圆弧曲面；孔壁为平面分段，切片软件可直接处理。
- 轮廓按竖直线截面取外包区间，适合凸轮廓；凹多边形会被填平凹陷处。
- 分段墙在相邻段之间仍有少量共面/内部重叠面，介意就用 Meshmixer / Netfabb 修复。
- 外壳圈偏移做了自交检测：尖角/窄槽处会逐步减小偏移量，仍自交则退回原轮廓（宁可少一圈，也不生成刺状线）；尚未实现 Clipper 级的布尔化 offset。
- 开孔超出墙面范围会自动裁剪；`keycap` 仍是四棱台，无圆角、无碗形顶面。
- 网格处理里的 `fillMeshHoles` / `computeNormalsAngleWeighted` 目前只作为无头 API 存在（自检直接调用），界面上没有入口。
- 查看器**不编辑导入的网格**：无选择、无变换、无网格修复、无测量；渲染是单方向光 Blinn-Phong，支持顶点色 / MTL `Kd` / 基础色贴图，但**不支持法线贴图、镜面反射贴图等完整 MTL 材质**。
- 颜色按顶点存储：多模型合并时缺色的一方补白；大网格简化后颜色按三角形取均值。STL 不携带颜色。
- 软件渲染，百万三角形级仍会慢；PCB 场景（几百到几千面）流畅。
- **GUI 参数面板已可选提供**（按 I），改 ini + F5 仍是默认、始终可用的工作流；面板不会写回 ini。
- glTF 读取是实用子集：只显示基础色贴图与蒙皮静止姿态，不支持法线贴图 / 骨骼动画 / 多场景；PLY 导出为 ASCII（载入支持 ASCII 与 binary_little_endian）。
- FBX / DAE / STEP / VDB 只进不出：FBX 不含骨骼 / 动画 / NURBS；DAE 不含完整材质与控制器；STEP 支持平面 / 圆柱 / 圆锥 / 球面 / 环面 / B 样条（含 NURBS 权重）B-rep 面与内孔（边曲线优先 PCURVE，缺失时直接采样三维线 / 圆 / B 样条），装配应用 `ITEM_DEFINED_TRANSFORMATION` 并逐实例展开（其它算子与 `MAPPED_ITEM` 会提示未展开），仍不读 `BEZIER_SURFACE`（丢面会明确提示）；VDB 是体素立方体表面而非等值面。USD 三种扩展名（USDA / USD 文本 / USDZ）可以另存为。

## 文件结构

```
main.cpp              渲染循环、轨道相机、交互与快捷键（加载/导出已拆出）
mesh_io.h/cpp         12 种读取 / 9 种写出的统一分派、文件对话框过滤器
mesh_formats.h        PLY / OFF / glTF / GLB 接口声明
ext_formats.h         FBX / DAE / STEP / VDB 只读 + USDZ/USDA/USD 读写接口声明
ext_common.cpp        zlib 解压、ZIP 读取、轻量 XML 解析、多边形三角化
fbx_io.cpp            FBX 7.x 二进制 / ASCII 静态网格（含 zlib 压缩数组）
dae_io.cpp            COLLADA source / accessor / primitive / 节点变换
step_io.cpp           STEP 实体扫描、边曲线双路径（PCURVE / 三维采样）、5 类参数曲面、带孔面三角化、装配变换
usdz_io.cpp           USDZ ZIP 解包 + USDA / 文本 USD Mesh 解析（crate 明确报错）
vdb_io.cpp            OpenVDB 头 / grid index / leaf 体素表面提取
ply_off_io.cpp        PLY（ASCII + 二进制）/ OFF（COFF/NOFF）读写
gltf_io.cpp           glTF 2.0 极简 JSON 解析、GLB 容器、base64 buffer、COLOR_0
model_manager.h/cpp   模型列表、简化显示/原始导出、并排、切换、导出网格收集
ui_panel.h/cpp        ImGui 参数面板（可关闭，关闭后为 no-op）
third_party/imgui/    vendored ImGui v1.90.9（MIT，GLFW + OpenGL3 后端）
hud.h/cpp             窗口内状态栏 / 消息历史 / 帮助面板（stb_truetype 跨平台文字纹理）
font_io.h/cpp         字体加载与文字光栅化（stb_truetype），跨平台中文字体探测
file_dialog.h/cpp     跨平台打开 / 另存为对话框（tinyfiledialogs，UTF-8 路径）
mesh.h/cpp            网格结构（含 UV/贴图）、几何图元、STL/OBJ 读写、保边界简化/角度法线/补洞
texture_io.h/cpp      图片解码（vendored stb_image）与独立贴图应用
third_party/stb/      vendored stb_image v2.34（public domain）
case_builder.h/cpp    配置解析、轮廓开孔、五种形状、分件生成
connectors.h/cpp      连接器面板开口库（usb_c / hdmi / rj45 / dc5521 等）
slicer.h/cpp          3D 切片引擎：三角-平面求交、轮廓缝合、外壳偏移、填充、G-code/SVG/DXF
math3d.h              Vec3 / Mat4（复用自黑洞项目）
selftest.cpp          无头回归自检（纳入构建，含切片/蒙皮/贴图/新格式/STEP 丢面/USD 边界/网格处理专项）
gui_capture.py        GUI 实拍脚本（ctypes + GDI，无 PIL，18 个场景）
full_check.py         全功能 + 资源占用检测，产出 test_reports/<时间戳>/report.md
tools/fetch_real_samples.py  下载真实 CAD 样本（sw_wobble.step，不入库），自检据此跑真实文件专项
tools/release.py      一键发布脚本（打包 Windows + 创建 Release，见下）
demo_model.*          同一模型的 PLY / OFF / glTF / GLB 四份演示文件
config*.ini           默认配置与各种示例
TUTORIAL.md           配置预设与建模教程
CHANGELOG.md          本轮改动变更说明（含 ImGui 源码清单与踩坑，便于团队同步）
PROJECT_STATUS.md     完整状态与踩坑记录
HANDOVER.md           main 分支接手入口摘要（新会话先读）
```

## 发布

发版一条命令搞定（自动扫描 DLL 依赖、打包、创建 GitHub Release 并上传）：

```bash
# 打包 Windows GPU/Software 两版并创建 Release
python tools/release.py v1.1.0

# 额外产出极简版（关 ImGui，软件渲染）
python tools/release.py v1.1.0 --lite

# 只打包不发布
python tools/release.py v1.1.0 --dry-run
```

Linux 二进制由 GitHub Actions 在推送 tag 时自动构建并上传到对应 Release（详见 `.github/workflows/release.yml`）。

## 产线部署提示

- **诊断**：每个包都带 `diag.bat`（Linux 用 `diag.sh`），双击输出本机 OpenGL 版本/渲染器，并给出「该用哪个包」的建议。
- **只读/还原环境**：程序默认把导出文件写到运行目录。若目录只读（还原卡、只读 U 盘、无盘工作站），可用 `--outdir <目录>` 或环境变量 `PCB_CASE_OUTDIR` 把导出指到可写位置：
  ```bash
  pcb_case.exe --outdir "D:\work\output"
  # 或
  set PCB_CASE_OUTDIR=D:\work\output
  ```
  ImGui 窗口状态（`imgui.ini`）已不再自动写盘，避免只读目录下的无谓写文件。
