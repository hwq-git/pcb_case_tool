# PCB Case Tool — 项目状态与交接

> **用途**：供下一个会话快速恢复上下文，避免重复踩坑、避免推翻已定决策。
> **接手入口**：`HANDOVER.md`（`main` 分支，已推送 GitHub）。本文保留完整历史与细节。
> **更新时间**：2026-12-08（发布自动化 `tools/release.py` + Release v1.0.3，244 项自检）
> **Git 状态**：`main` 分支，最新 Release `v1.0.3`：https://github.com/hwq-git/pcb_case_tool/releases/tag/v1.0.3 （GPU / Software 两个 zip，含 STEP 装配变换、真实 SW 装配体验证、B 样条曲面补全等；依赖闭包已用 objdump 递归扫描）。发布已脚本化：`python tools/release.py v1.0.x`。历史 Release `v1.0.2`：https://github.com/hwq-git/pcb_case_tool/releases/tag/v1.0.2 ；历史 Release `v1.0.1`：https://github.com/hwq-git/pcb_case_tool/releases/tag/v1.0.1 ；历史 Release `v1.0.0`：https://github.com/hwq-git/pcb_case_tool/releases/tag/v1.0.0 ；历史修复 `5984a3c`（STEP B-rep 曲面与内孔修复，178→182 项）、`1bc6379`（新格式同步）、`45cac05`（OBJ 贴图位置修复 158→165 项）。历史修复 `557dde4`（贴图颜色 / UV 修复 157→158 项）。历史批次：`a484861` = 3D 文件贴图支持（145→157 项）；`acc8e43` = 蒙皮修复（142→145 项）；`ab440cf` = ImGui 可选面板 + main.cpp 分层 + 6 种格式 + 121 项自检；`c0821b6` 交接文档；`ee0c5a8` 颜色渲染。
> **项目路径**：`C:/Users/Administrator/WorkBuddy/spaces/2026_11_19_08-27-44/pcb_case_tool`
> **规模**：核心 C++11 约 2100 行（新增 HUD / 文件对话框 / 回归自检）、11 份配置（config.ini + 10 个形状/场景）、README/TUTORIAL、7 张预览图

---

## 1. 先读这段：项目定位与不要重启的方向

需求经过三次收敛，**当前范围是最终结果，不是待办清单**：

1. 起初讨论「能否在这台老机器上自研 3D 动画建模渲染软件」→ 结论：对标 Blender 不现实，自用轻量工具可行。
2. 用户首个目标「重现假面骑士初代本乡在手术台上被改造的场景」→ 用户自己判断不切实际，主动降级。
3. **最终定位**：「查看 3D 文件 + 给自己的 PCB 板建模外壳」← 项目实际交付范围。

**已明确放弃，不要当作待办重新提出**：

- 动画系统 / 关键帧 / 四元数插值 / 时间轴
- 编辑器编辑态：选择、变换 gizmo、撤销栈、网格拓扑操作
- 对标 Blender 的完整功能集；PBR、光追、阴影贴图、全屏后处理
- **纯 C 路线**：早期讨论曾建议纯 C（GLFW + GLAD + cglm + cimgui）。后来发现用户已有 `blackhole_simulation` 项目用 C++11 写通了 OpenGL，改为沿用 C++11。**不要再建议迁回纯 C**。
- **引入 ImGui 作为唯一 UI**：现已 vendored 官方 ImGui v1.90.9，但只作为**可选**参数面板；`config.ini` + 快捷键方案始终保留，`-DPCB_ENABLE_IMGUI=OFF` 可完全关掉面板。不要再移除替代方案。

**已定且验证过的技术决策**：

| 决策 | 原因 |
|---|---|
| C++11 + CMake + MinGW UCRT64 | 复用黑洞项目已验证的 `Vec3`/`Mat4` 与轨道相机，起点不是零 |
| OpenGL 3.3 Core / GLSL 330，单方向光 Blinn-Phong | 由 Mesa llvmpipe 软件渲染提供；HD3000 硬件只到 OpenGL 3.1 |
| 分段墙算法而非 CSG | 侧壁开孔按边界切成矩形段生成盒子，稳定、零外部几何库依赖 |
| 配置文件热重载（F5）而非 GUI 参数面板 | 用户是程序员，改 ini 比做 UI 更快；本轮在保留该方案的前提下**新增可选 ImGui 面板** |
| ImGui vendored 源码而非系统包 | UCRT64 无独立 ImGui 包；官方 v1.90.9 仅取核心 + GLFW/OpenGL3 后端（约 2MB），MIT 许可 |
| ImGui 事件由主程序转发而非后端接管回调 | 本机 `glfw3.dll` 上 `ImGui_ImplGlfw_InstallCallbacks` 段错误；`install_callbacks=false` + 显式 `onKey/onChar/onMouse/onCursor/onScroll` 稳定 |
| 窗口内文字用 GDI 位图纹理 | 中文/任意路径都要显示，又不引入 ImGui 或字体资源 |
| 文件对话框用 Windows 原生 comdlg32 | 零外部依赖，宽字符 API 天然支持中文路径 |
| 导出二进制 STL | 切片软件可直接读取 |
| 大模型自动简化（仅显示，不写回） | 软件渲染下 67 万面无法交互 |

---

## 2. 环境与一键复现

- **硬件**：i3-2370M 2C/4T 2.4GHz、8GB RAM、Intel HD 3000（无独显）、Win10
- **工具链**：GCC 16.2（MSYS2 UCRT64，`/c/msys64/ucrt64`）、CMake 4.5、Python 3.13
- **依赖**：`glfw3 3.3`、`GLEW`、`OpenGL`（CMake `find_package`）
- **运行时 DLL**：`opengl32.dll`（Mesa）、`glew32.dll`、`glfw3.dll`，放在项目根目录、被 `.gitignore` 排除

```bash
cd pcb_case_tool
./build_mingw.sh                  # 编译，自动复制 exe 到根目录
./run.sh                          # 启动（必须走这个）
./run.sh config_sphere.ini        # 指定配置启动
./run.sh "D:/中文路径/模型.obj"   # 命令行直接打开 3D 模型
./run.sh a.stl b.obj              # 一次打开多个模型（并排显示）
./build/selftest.exe              # 单独跑 206 项回归自检
python gui_capture.py gui_shots   # GUI 实拍（按键 / 多文件拖放 / 另存为）
python gui_capture.py gui_shots_new imgui formats  # ImGui 面板 + 四种新格式
python gui_capture.py gui_shots_slice slice slice_export slice_imgui  # 切片预览/导出/面板
cmake -S . -B build_noimgui -G "MinGW Makefiles" -DPCB_ENABLE_IMGUI=OFF  # 降级构建
```

**四个硬性注意**：

1. **必须走 `run.sh`**：它设置 `GALLIUM_DRIVER=llvmpipe` 并准备 Mesa DLL。直接双击 exe 会走 ZINK/Vulkan 后端，报窗口创建失败 / 黑屏。
2. **编译前先关掉正在运行的 `pcb_case.exe`**：exe 被占用时复制失败（已修成不静默吞错），否则会一直运行旧版本。排查手法是对比 `main.cpp` / `pcb_case.exe` / `build/pcb_case.exe` 三者时间戳。
3. **`build_mingw.sh` 开头会 `rm -rf build`**：临时测试脚本别放 `build/`，放项目根目录或 `/tmp`。
4. **构建脚本会在复制 exe 之前自动跑 `selftest.exe`**：自检失败即 `set -e` 中断，`pcb_case.exe` 不会更新；这是故意的，别把它当成构建脚本坏了。

---

## 3. 已完成功能（全部实测通过，非「应该能跑」）

### 3.1 3D 文件查看

| 能力 | 实现位置 | 验证情况 |
|---|---|---|
| STL 二进制 + ASCII 载入 | `mesh.cpp / loadSTL` | 按文件大小 `84+50×N` 判定；真实 `BASE.stl` 59988 面加载成功 |
| OBJ 载入 | `mesh.cpp / loadOBJ` | 支持 `v`/`vn`/`f`、`v/vt/vn`、`v//vn`、四边形三角化、负索引、UTF-8 BOM、CRLF；真实 ZBrush OBJ 673910 面加载成功 |
| 中文 / 空格路径 | `openMeshFile` / `saveMeshFile` | UTF-8→UTF-16 宽字符打开，覆盖 STL/OBJ/配置读写；两个真实中文路径文件拖放与命令行均成功 |
| 拖放打开 | `main.cpp / dropCB` | 真实 `WM_DROPFILES` 模拟验证通过 |
| 命令行打开模型 | `gPendingModel` | `./run.sh "路径/模型.obj"` |
| 大模型自动简化 | `mesh.cpp / simplifyMesh` | 顶点聚类 + 逐面法线，超 4 万面触发；67 万 → 6.1 万面，绕序 0 错误，悟空手办轮廓完整 |
| 查看模式 | `gUserLoaded` | 载入模型后只画模型、相机以模型取景，不再与默认外壳叠加；F5 回到建模模式 |

### 3.2 参数化建模（PCB 外壳）

- 读 `config.ini`：板宽/深/厚、元件高度、间隙、壁厚、底厚、顶盖厚、顶盖开关、安装柱开关与半径
- 安装孔列表 `hole = x, z, 孔径` → 生成带中心螺丝孔的圆环柱
- 侧壁开孔 `cutout = 面, u中心, 宽, 底高, 高`（面 0/1/2/3 = 前/后/左/右）→ 分段墙算法，开孔区几何确实为空
- 绿色 PCB 板 + 橙黄色元件占位盒，用于直观检查外壳是否包得住
- `S` 导出 `case_output.stl`（二进制），按 F5 热重载配置立即重建

### 3.3 五种形状预设（`shape` 字段）

| shape | 说明 | 示例配置 |
|---|---|---|
| `box`（默认） | 矩形 PCB 外壳 | `config.ini` |
| `sphere` | UV 球体 | `config_sphere.ini` |
| `ellipsoid` | 三轴椭球 | `config_ellipsoid.ini` |
| `keycap` | 四棱台键帽 | `config_keycap.ini` |
| `plate` | 带矩形开孔平板 | `config_laptop_a/b/c/d.ini` |

几何图元：`addBox` / `addCylinder` / `addTube` / `addEllipsoid` / `addFrustum`。非 box 模式自动隐藏 PCB 板与占位盒。8 份配置全部通过无头自检（配置解析、绕序、开孔有效性、STL 导出）。

### 3.4 交互

左键旋转 / 右键平移 / 滚轮缩放（轨道相机）、`F5` 重建、`S` 导出、`W` 线框、`B` 板子显隐、`K` 占位盒显隐、`G` 网格显隐、`R` 重置相机、`H` 帮助。启动时 `SetConsoleOutputCP(CP_UTF8)` 解决中文乱码。

### 3.5 工程与文档

- Git 仓库已建，6 次提交，`.gitignore` 排除 `build/`、`*.exe`、`*.dll`、`case_output.stl`、`*.log`、`config.bak`
- `README.md`（快速开始 / 操作 / 配置 / 实现要点 / 已知限制）
- `TUTORIAL.md`（五种形状参数、笔记本 A/B/C/D 面、坐标系、工作流、8 条 FAQ）
- `test_model.obj`（低模钻石，8 面，用于验证拖放）
- 预览图：`preview.png`、`preview_sphere.png`、`preview_laptop_c.png`、`preview_real_model.png`

### 3.6 本轮补齐（4.1 中除「GUI 参数编辑」外的 6 项，全部实测通过）

| 项 | 实现 | 验证 |
|---|---|---|
| 窗口内状态栏 / 文字提示 | `hud.h/cpp`：GDI 把中文画进 32bpp DIB，上传为 GL 纹理，屏幕空间 quad 叠加；顶部信息条 + 底部最近 4 条消息（按级别着色）+ H 帮助面板 | GUI 实拍：中文清晰、无乱码、无上下翻转；导出/加载/切换消息逐条可见 |
| 顶盖 / 底盒分件导出 | `buildCaseParts(cfg, base, lid)`：`buildCase()` = 二者合并；`Shift+S` → `case_bottom.stl` + `case_lid.stl`，`Shift+E` 导出 OBJ | 实拍消息：704 + 12 三角形；自检「整体 = 底盒 + 顶盖」11 份配置全过 |
| 圆形 / 异形开孔 | `round_cutout` / `ellipse_cutout` / `poly_cutout` / `round_slot` / `ellipse_slot` / `poly_slot`；统一 `Profile` 轮廓 + 条带化带斜面六面体，**没有引入 CSG** | 自检用射线证明孔中心贯通、非开孔区实心、存在倾斜孔壁；实拍圆孔/三角孔/六边形孔边缘平滑 |
| 导入模型导出 / 另存 | 查看模式 `S`/`E` 导出 `model_export.*`，用**未简化的原始网格**；`Ctrl+S` 调 `GetSaveFileNameW` 自选文件名与格式；`O` 用 `GetOpenFileNameW` 多选 | 实拍 `my_custom_name.obj` 导出成功（首行 `# PCB Case Tool - generated`）；导入模型导出 8 三角形 STL |
| OBJ 导出 | `saveOBJ`（`v` / `vn` / `f a//a`）+ `saveMeshAuto` 按扩展名分派 | 11 份配置 STL/OBJ 导出回读面数一致；未知扩展名被拒绝 |
| 多文件拖放 | `dropCB` 遍历全部路径；模型列表沿 X 并排，`[` `]` 切换单件、`A` 显示全部、命令行也支持多个模型 | 实拍「已加载 3 个文件，672 → 672 三角形」并排 3 个模型；`]` 切换到 `模型 1/3` |

配套交付：`selftest.cpp`（97 项无头回归自检，接入 `build_mingw.sh`，失败即中断构建）、
`gui_capture.py`（ctypes + GDI 实拍，模拟按键 / 多文件拖放 / 另存为）、
`config_round_cutout.ini` / `config_round_slot.ini`、3 张新预览图、README/TUTORIAL 全面更新。

### 3.7 颜色渲染（2026-11-27 新增，编译 + 97 自检 + GUI 实拍通过）

| 能力 | 实现位置 | 验证 |
|---|---|---|
| OBJ 顶点色 `v x y z r g b` | `mesh.cpp / loadOBJ`：0..1 与 0..255 自动判别；颜色进 `Mesh::col` | `test_vertex_color.obj` 实拍彩色渐变；自检数值与归一化 |
| MTL `Kd` / `usemtl` | `loadOBJ` 内只读同目录 `.mtl` 的 `newmtl`/`Kd`，顶点色优先 | `test_color_model.obj` 实拍上半红/下半青；按 C 后变统一蓝色 |
| ini 配置颜色 | `CaseConfig` 5 个颜色字段 + `parseColor`（`#RRGGBB` / `r,g,b`），F5 生效 | `config_colors.ini` 实拍紫色外壳、绿色板子从开孔露出 |
| 着色器与合并/简化 | location=2 颜色属性、stride 36；`uUseVertexColor` 开关；`mergeMesh` 缺色补白、`simplifyMesh` 逐面均值 | 97 项自检含数组长度、导出回读、简化保色；GUI 截图对比 |
| OBJ 颜色导出 | `saveOBJ` 写扩展语法 `v x y z r g b`，回读无损；STL 不携带颜色 | 自检导出→回读逐分量一致 |

操作：**C** 切换顶点颜色开/关；顶部提示条已显示 `C 颜色`。
已实拍截图：`gui_shots_color/shot_color_case.png`、`shot_color_mtl.png` / `_off.png`、`shot_color_vc.png` / `_off.png`；
根目录 `preview_color.png` 取其中 MTL 彩色图。

### 3.8 可选 ImGui 面板 + main.cpp 分层 + 六种格式（2026-11-27 新增，编译 + 121 自检 + GUI 实拍通过）

| 项 | 实现 | 验证 |
|---|---|---|
| ImGui 可选面板 | `third_party/imgui/` vendored v1.90.9（MIT）；`ui_panel.h/cpp` 封装；按 **I** 开关；可改 shape/尺寸/颜色并「应用并重建」，「从 ini 重载」，面板内选模型/导出格式 | 实拍 `gui_shots_new/shot_imgui.png` 中文可读；`shot_imgui_closed.png` 证明 I 可关闭；`-DPCB_ENABLE_IMGUI=OFF` 构建 + 121 自检 + exe 启动均通过 |
| 替代方案保留 | 面板不写回 ini；`config.ini` + F5 / 快捷键照旧；关闭 ImGui 时 `UiPanel` 全部接口为 no-op | 代码中 `keyCB` 在面板未捕获文本时优先处理 I，其它快捷键仍由原逻辑处理 |
| main.cpp 分层 | `mesh_io.cpp` 统一全部格式分派；`ply_off_io.cpp` / `gltf_io.cpp` 新格式；`model_manager.cpp` 加载/简化/并排/切换/导出网格收集 | `selftest` 第 6 节直接测 `ModelManager`，无需 OpenGL |
| PLY / OFF | PLY 读 ASCII + binary_little_endian（property list 计数/索引类型可配置），写 ASCII + uchar 颜色；OFF 读 OFF/COFF/NOFF，写 COFF | 三种格式回读面数一致；PLY 量化颜色误差 ≤1/255；COFF 颜色无损 |
| glTF 2.0 / GLB | 内嵌极简 JSON 解析 + base64；读 POSITION/NORMAL/COLOR_0/indices、节点 matrix/TRS；写完整 GLB 或 data URI `.gltf`；**后续补充 CPU 蒙皮静止姿态（见 3.10）** | GLB / glTF 回读 8 面一致；`COLOR_0` 导出回读一致 |
| 文件对话框 | 过滤器由 `mesh_io.cpp` 统一生成，打开/另存路径共用 `mesh_io.cpp` 的格式表；无扩展名按过滤器补后缀（后缀表与过滤器同源） | 代码路径 + 自检覆盖分派，另存为对话框沿用剪贴板粘贴手法 |

演示文件：`demo_model.ply/.off/.glb/.gltf`（同一钻石模型），实拍 `gui_shots_new/shot_formats.png` 显示 4 个并排。

### 3.9 3D 打印切片（2026-11-27 新增，`dev/3d-slicing` 分支，编译 + 142 自检 + GUI 实拍通过）

| 项 | 实现 | 验证 |
|---|---|---|
| 切片引擎（无图形依赖） | `slicer.h/cpp`（纳入 `CORE_SOURCES`）：沿模型 **Y 轴**按层高取三角-平面交线 → 端点哈希缝合闭环 → 共线化简 → 角平分线向内偏移出外壳圈 → 扫描线填充（even-odd 判定内外）→ 顶/底实心层 | 盒体 / 圆管（内孔不填充）/ 球体切片均通过；层高 4mm 盒体得 3 层 |
| 三类输出 | `buildGCode` / `saveGCode`：毫米、M82、G28、`;LAYER:n`、外壳+填充+实心层挤出量 E（耗材截面积换算）、M84；`saveSliceSVG`（每层 `<g id="layer-N">` + `<path>`）；`saveSliceDXF`（AC1015 + LWPOLYLINE 图层） | G-code 指令齐全、E 单调 >0、文件回读一致；SVG/DXF 结构断言通过 |
| 配置读取 | `loadSliceConfig` 读 12 个 `slice_*` 键，缺键保留默认值；`config.ini` 加注释掉的参数段 | ini 解析断言通过；默认全注释不影响旧行为 |
| GUI 预览 | `main.cpp`：`L` 首次自动切片并把预览层设在**中间层**，橙色当前层 + 蓝色相邻层轮廓；`,` / `.` 翻层，`F6` 重切，`P` / `Shift+P` / `Ctrl+Shift+P` 导出；顶部 HUD 显示 `切片 n/N 层` | 实拍 `gui_shots_slice/shot_slice.png`：状态栏「切片 54/107 层」，模型腰部橙色/蓝色轮廓清晰；`shot_slice_off.png` 对照无轮廓 |
| ImGui 面板集成 | `ui_panel.h/cpp` 顶部默认展开「3D 打印切片」区：层高/线宽/外壳圈数/填充密度/角度/实心层/XY 居中 + 「应用参数并重新切片」+ 预览层滑块 + 三个导出按钮 | 实拍 `gui_shots_slice/shot_slice_imgui.png` 中文可读、控件齐全；`P` 导出三格式均成功（G-code 946KB / SVG 119KB / DXF 151KB） |

**坐标约定**：模型 Y → 打印机 Z，模型 X/Z → 打印机 X/Y；切片用**未简化的原始网格**（导入大模型的显示简化不影响打印精度）。

**踩坑（本轮新增）**：

| 现象 | 根因 | 修复 |
|---|---|---|
| 外壳偏移角退化、轮廓点乱飞 | 闭合轮廓把起点重复追加，且三角形对角线产生共线点 | 缝合时闭合不再追加起点；`simplifyCollinear` 去共线点 |
| 轮廓被拆成 N 段（每段一条边） | `SlicePath` 默认 `closed=true`，缝合循环第一次迭代就退出 | 默认改为 `closed=false`，由缝合闭环时置 true |
| G-code 挤出量解析测试偏移 | `sscanf(g.c_str()+pos+1, ...)` 从空格后一位开始读 | 改为 `pos+2` 跳过空格与 E |
| 编译报 `near` 重定义 | Windows 头文件宏污染 | 局部变量 `near` 改名 `adjacent` |
| GUI 实拍看不到轮廓线 | 截图拍在切片完成前；且检测阈值过严（实际颜色 RGB 237/201/95） | 延长拍图等待；像素统计对比开关截图确认轮廓确实渲染 |

### 3.10 glTF / GLB 蒙皮角色修复（2026-11-27，编译 + 145 自检 + GUI 实拍通过，已提交 `acc8e43`）

**现象**：用户提供的两个带骨骼角色文件（`.gltf` + 同目录 `.bin`、`.glb`）能加载，HUD 也显示 11511 三角形，画面却只有地面网格、看不到人物。

**根因**：这两个文件顶点在**绑定空间**（坐标 0.01 量级），真实形体必须由 `JOINTS_0`/`WEIGHTS_0` 与关节矩阵还原到约 3.5 单位。旧 `gltf_io.cpp` 只读 POSITION/NORMAL，忽略骨骼；结果模型缩成原点附近 0.036 单位的团块，相机最小距离又是 20 单位，小到亚像素。

| 项 | 实现 | 验证 |
|---|---|---|
| CPU 蒙皮 | `readVec4Accessor` 读 JOINTS_0（byte/short）+ WEIGHTS_0（归一化），`readMat4Accessor` 读 inverseBindMatrices（MAT4，支持 byteStride）；`buildNodeWorld` + `buildSkins` 预计算 `关节世界矩阵 × IBM`；每顶点最多 4 骨加权还原静止姿态 | 合成带骨骼 glTF：关节平移 10、网格节点平移 100，断言顶点只落在 10..11；自检 3 项专项全过 |
| 变换语义 | 蒙皮网格**不再施加节点自身 transform**（关节矩阵已含世界变换，重复会多放大 1.52×）；法线改 `applyDir` 只取 3×3，避免节点平移污染 | 上述「不重复施加」断言 + 全部旧 glTF 回读断言通过 |
| 相机取景 | `resetCamera` 最小距离 20 → 2，按 `span*1.8` 取景，避免小模型被推远 | 实拍 `gui_shots_skin/shot_gltf.png`、`shot_glb.png`：角色与伞占画面大部分，轮廓清晰 |
| 兼容性 | 非蒙皮 glTF/GLB、6 格式导出、切片、建模模式全部沿用原路径；`-DPCB_ENABLE_IMGUI=OFF` 降级构建同步验证 | 主构建 145/145；降级构建 145/145 |

**边界**：只还原静止（bind）姿态，不播放 glTF 动画、不做逐帧变形；贴图支持见 3.11；不读多场景、外部多 buffer。

### 3.11 打开 3D 文件时支持贴图（2026-11-27，编译 + 157 自检 + GUI 实拍通过，已提交 `a484861`）

| 项 | 实现 | 验证 |
|---|---|---|
| 图片解码 | vendored `stb_image.h` v2.34（public domain）放到 `third_party/stb/`，`texture_io.cpp` 解码 PNG/JPEG/BMP/TGA/GIF/PNM/PSD/PIC/HDR 为 RGBA8；独立编译单元关闭 `-Wall -Wextra` | 自检用 `test_texture.png` 验证 64×64 RGBA8 与四色分区 |
| 网格数据 | `Mesh` 新增 `uv` / `texId` / `textures`；`mergeMesh` 按名称+内容去重重映射索引（多 primitive 常共用一张图）；`simplifyMesh` 逐面保留 UV/贴图；独立图片无 UV 时按 XZ 包围盒生成平面 UV | 合并去重、索引重映射、简化保留均纳入自检 |
| glTF / GLB | 解析 `images`（外部 uri / data URI / GLB bufferView）、`textures`、`materials.pbrMetallicRoughness.baseColorTexture`；读 `TEXCOORD_0`，`baseColorFactor` 作为调制色；glTF 贴图标记 `flipY=true` | 用户两个角色：`.gltf` 同目录 JPG 与 `.glb` 内嵌 PNG 均解码（512²/1024²），实拍显示泳装与伞的彩色贴图 |
| OBJ / MTL | 解析 `vt` 与 `map_Kd`（含相对路径、中文目录走宽字符）；`Kd` 作为贴图调制色；未使用贴图的模型数组保持为空 | `test_texture.obj/.mtl/.png` 四色棋盘 GUI 实拍正确 |
| 独立图片 | 图片与模型一起打开/拖入/命令行传入：1 张覆盖全部模型，多张按顺序对应（不足循环）；模型列表无图片时报错提示 | `test_model.obj + test_texture.png` 实拍：HUD 显示「1 个含贴图」 |
| 渲染 | VS 新增 location=3 UV，FS 用 `sampler2D` 采样并按 `uTexFlip` 翻转 V；索引按贴图分组重排、逐组绑纹理；贴图对象 `color` 强制白色避免二次着色；`C` 关闭顶点色后贴图仍在 | 实拍 `gui_shots_texture/shot_gltf.png`、`shot_glb.png`、`shot_gltf_c_off.png`；主构建 157/157，降级构建 157/157 |

**踩坑**：`MeshTexture.flipY` 必须逐贴图记录——早期误判 glTF 需要翻转 V，实际 stb 解码后首行就是图片顶行、直接上传后 v=0 已对应顶行，再翻一次会上下颠倒；glTF 材质 `baseColorFactor` 是调制色而非替代色，有贴图时仍要写入 `col`，否则 `C` 键语义会变；`mergeMesh` 若不去重，同一张 1024² 贴图会随 primitive 重复上传多份。

### 3.12 贴图颜色 / UV 修复（2026-11-27，编译 + 165 自检 + GUI 实拍通过）

用户提供单个 GLB（泳装角色 + 伞）时颜色发白、贴图方向与在线查看器不一致；模型与图片分开打开时位置更乱。定位到三个独立问题并修复：

| 现象 | 根因 | 修复 |
|---|---|---|
| 整体发白、皮肤/泳装饱和度明显偏低 | PNG/JPEG 解码结果是 sRGB 字节，着色器末尾却又做 `pow(1/2.2)`；纹理按线性上传等于做了两次 gamma | `makeTextureGL` 改用 `GL_SRGB8_ALPHA8` 内部格式，由 GL 先转线性，再交给原有色调映射与 gamma 输出 |
| 伞橙色扇形与参考图左右相反、贴图上下/左右错位 | 误以为 glTF UV 原点在左上就必须在采样时翻 V；但 stb 首行即顶行、直接上传后 v=0 已对应顶行，再翻一次等于镜像 | glTF 图片解码改为 `flipY=false`（OBJ 当初也被一并改成 false，**后发现是错的，见 3.13**） |
| 超过 4 万面简化后贴图塌成单色块 / 外置贴图看起来完全错乱 | `simplifyMesh` 把三角形 3 个顶点的 UV 都写成首顶点 UV | 逐顶点保留原始索引对应的 UV 与 texId；新增专项断言防止回归 |

附带修正：`baseColorFactor` 现在也调制 `COLOR_0`（glTF 规范语义）；UV/COLOR_0/JOINTS_0/WEIGHTS_0 按 `accessor.normalized` 决定是否归一化；外部 `.bin` 与图片 URI 先做百分号解码，兼容中文/空格路径。

**验证**：`./build_mingw.sh` **158 / 158**（当时数字）；GUI 实拍 `gui_shots_texture_fix/shot_user_texture.png`、`shot_angle2.png`（正面）中泳装、伞橙色扇形与参考图一致，颜色不再发白；`shot_external_front.png`（GLB + 独立 PNG）贴图沿 UV 连续分布，不再出现错乱色块。

### 3.13 OBJ 贴图位置错乱修复（2026-11-28，编译 + 165 自检 + GUI 实拍通过）

用户提供哪吒手办 OBJ + 独立贴图（`material_0.png`）时模型出现红黑乱色块、贴图位置完全不对。定位到两个独立问题：

| 现象 | 根因 | 修复 |
|---|---|---|
| 贴图被平铺到俯视投影、颜色与身体部位完全对不上 | `loadOBJ` 把 UV 写入绑在 `anyTex`（MTL 是否成功加载 `map_Kd`）上；该 OBJ 缺 `material.mtl`，导致 22837 个 `vt` 全被丢弃。之后独立贴图走 `applyTextureToMesh`，发现 `hasUV()` 为假就退化成 **XZ 平面投影**，整张图被平铺到俯视图 | `loadOBJ` 无条件保留 `vt` 原始 UV（不依赖 MTL），顶点缺 `vt` 索引时记 -1 而非误用 0；`texId` 仍只在 `anyTex` 时写入 |
| 保留 UV 后贴图上下颠倒（脸/发髻错位、糊成色块） | 3.12 为修 glTF 误把 **OBJ 也改成 `flipY=false`**。实际两种 UV 原点约定不同：OBJ/Blender 原点在左下（v=0 是图片底行）需翻转 V，glTF 规范原点在左上不翻转 | `mesh.cpp` 的 MTL `map_Kd` 改回 `flipY=true`；新增 `textureNeedsFlipV()`，独立贴图按目标模型扩展名决定 V 方向（obj=true / gltf,glb=false） |

**验证**：`./build_mingw.sh` **165 / 165**（新增 7 项 OBJ UV/方向专项：缺 MTL 保留 UV、不误判含贴图、独立贴图沿用原始 UV、OBJ+独立图片翻转、GLB+独立图片不翻转等）；GUI 实拍 `gui_shots_nezha/final2.png`（原始 OBJ + 原始贴图，正面）中哪吒黑发双丸子头、清晰五官、金色铠甲、红色混天绫、火尖枪、莲花底座全部位置正确；`regression_swimsuit.png` 确认泳装 GLB 未被本轮改动破坏。

### 3.14 新增 FBX / DAE / STEP / USDZ / VDB 只读导入（2026-11-28，编译 + 178 自检 + GUI 实拍通过）

读取格式从 6 种扩到 12 种（导出仍为原 6 种），全部走 `mesh_io.cpp` 分派；新增格式共享 `ext_common.cpp` 的 zlib 解压、ZIP 中央目录读取、轻量 XML 解析与耳切三角化，不引入大型几何库。

| 格式 | 实现 | 验证 / 边界 |
|---|---|---|
| FBX 7.x 二进制 + ASCII | `fbx_io.cpp`：节点树 + 属性数组（zlib 压缩）、Geometry 多边形、LayerElement UV/Normal/Color、Model 变换与 Connections | 合成 GLB? 不，合成 FBX 夹具 2 三角形；不支持 6.x / 骨骼动画 / NURBS |
| COLLADA 1.4/1.5 | `dae_io.cpp`：source/accessor、triangles/polylist/polygons、节点 matrix/TRS、diffuse 颜色与贴图 | 夹具 2 三角形 + UV 逐顶点保留；不支持控制器 / 完整材质 |
| STEP / STP | `step_io.cpp`：实体扫描、POLY_LOOP / EDGE_LOOP 顶点环、耳切三角化、简单颜色 | 夹具 2 三角形；曲面 B-rep 当时跳过（已在 3.15 补齐常见曲面） |
| USDZ / USDA | `usdz_io.cpp`：ZIP 解包 + USDA 文本层 Mesh（points / faceVertexIndices / UV / xformOp） | 夹具 2 三角形；仅 USDA 文本层，USDC 明确报错 |
| OpenVDB | `vdb_io.cpp`：头 / grid index / leaf mask + 值解压，输出体素外表面（跳过内部面） | 夹具 4 体素 → 36 三角形；不做 marching cubes、blosc 不支持、体素上限 5 万 |

**验证**：主构建与 `-DPCB_ENABLE_IMGUI=OFF` 降级构建均 **178 / 178**（新增 13 项：格式列表、五格式加载、包围盒/法线、DAE UV、未知扩展名）；GUI 实拍 `gui_shots_ext/shot_user_texture.png`（五模型并排，HUD 显示 44 三角形）、`single_fbx.png` / `single_dae.png` / `single_step.png` / `single_usdz.png` / `single_vdb.png`。独立贴图对 DAE/FBX/USD 按左下原点翻转 V，glTF 仍不翻转。

### 3.15 STEP B-rep 曲面导入修复（2026-12-01，编译 + 182 自检 + GUI 实拍通过）

**现象**：用户打开 `D:/Backup/Downloads/M3.step`（M3 六角螺母，21 个面：平面 / 12 个圆锥倒角 / 圆柱孔 / 带内环端面）时只看到破碎尖片，中心孔与倒角完全丢失（见原始反馈截图）。

**根因**：旧 `step_io.cpp` 只取每条 `EDGE_CURVE` 的两个端点当直线，且只取第一个 `FACE_BOUND`，所有圆弧、双曲线倒角与内孔都被丢弃。

| 修复点 | 实现 |
|---|---|
| 实体扫描 | 支持 `#n = ( A(...) B(...) );` 复杂实体，提取 `B_SPLINE_CURVE_WITH_KNOTS` 与有理权重 |
| 参数曲面 | `PLANE` / `CYLINDRICAL_SURFACE` / `CONICAL_SURFACE` 的统一 eval / inverse |
| PCURVE 采样 | 解引用 `PCURVE → DEFINITIONAL_REPRESENTATION → 曲线`，支持 LINE / CIRCLE / B 样条；VECTOR 方向正确解析；圆柱整圆在参数域是跨越一整圈的直线，补出一个周期 |
| 带孔面 | 外环 + 内环按面积分类，统一方向后用无重复点桥接成简单多边形，再耳切三角化 |
| 缝边 | `SEAM_CURVE` 同一曲面两条 PCURVE 按正向 / 反向分别取；参数域整圆退化时尝试 ±2π 平移恢复面积 |
| 一致性 | 三维边曲线缓存：每个 `EDGE_CURVE` 只按弧长采样一次，相邻面投影同一三维点列，消除渲染黑缝 |
| 向后兼容 | 保留 `POLY_LOOP` 直接三角化路径（`ext_demo.step` 夹具的 PLANE 法线与顶点不一致，走三维兜底） |

**验证**：`./build_mingw.sh` **182 / 182**（新增 4 项：M3 加载 / 尺寸 6.35×5.5×2.4 / 正体积 / 中心孔半径 1.5）；GUI 实拍 `gui_shots_step/shot_user_texture.png` 显示完整六角螺母、连续倒角与可见孔壁；回归夹具 `step_brep_m3.step`（用户原文件副本）已纳入仓库。

**踩坑**：Cox–De Boor 基函数数组需多留一个槽（`i=n, k=1` 会读 `b[n+1]`）；桥接多边形不能重复首尾点，否则耳切会跨孔连边；ORIENTED_EDGE 的 `.F.` 只需反转一次（不要既反向传端点又反转采样结果）。

### 3.16 参考 assimp / tinygltf / IfcOpenShell 审计各格式（2026-12-01，编译 + 191 自检 + GUI 实拍通过）

**起因**：用户反馈 3.15 的正视图里孔壁仍收成锥形。根因是公共 `ext::triangulatePolygon` 把边界上的共线采样点当成“三角形内部有点”，所有耳朵被堵死后退化成从首点出发的扇形三角化——圆柱面被撕成锥面。

| 参考项目 | 学到的做法 | 本项目修复 |
|---|---|---|
| IfcOpenShell（OCCT 网格器） | 每个 B-rep 面独立网格化，孔由面边界自然处理；反向面交换三角形绕序 | `ext_common.cpp` 耳切改为严格内部判定 + 预剔除共线点 + 修正反向索引映射；M3 正视孔壁恢复等半径圆孔，面数 2687→1643 |
| tinygltf | accessor 支持 `byteStride` / `normalized` / `sparse`，primitive 支持 TRIANGLES/STRIP/FAN，并校验索引范围 | `gltf_io.cpp` 统一分量读取并应用 sparse 覆盖；新增 TRIANGLE_STRIP / TRIANGLE_FAN 展开 |
| assimp FBX / Collada / USD | FBX `GlobalSettings.UnitScaleFactor` 与 UpAxis 根节点变换；DAE `<unit meter>` + `up_axis`；USD `metersPerUnit` / `upAxis` | `fbx_io.cpp` / `dae_io.cpp` / `usdz_io.cpp` 读取元数据并统一施加缩放与 Z/X-up→Y-up 旋转；无元数据的旧文件保持原样 |

**验证**：`./build_mingw.sh` **191 / 191**（新增 9 项：glTF sparse + strip、DAE 单位/上轴、FBX 单位/上轴、USD 单位/上轴、STEP 孔壁非锥化等）；`-DPCB_ENABLE_IMGUI=OFF` 降级构建同样 191 / 191；GUI 实拍 `gui_shots_step/shot_step_front.png` 为贯通圆孔、无锥形汇聚。截图脚本新增 `step_front` 场景（左键拖动回正视角）。

**边界**：仍未引入第三方几何库；B 样条曲面、NURBS 曲面、骨骼动画、FBX 材质贴图等保持原有边界；VDB 仍为体素立方体表面。

### 3.17 圆柱孔壁网格补齐（2026-12-01，编译 + 192 自检 + 双视角 GUI 实拍通过）

**现象**：3.16 后正视图虽不再是锥面，但孔壁仍然为空：圆柱面只生成了 3 个退化三角形；斜视角下孔内是黑洞。

**澄清**：IfcOpenShell 本身用 C++ `ifcparse` 读 IFC（STEP/EXPRESS）文件，几何三角化交给 **OpenCascade C++ 内核** 的 `BRepMesh_IncrementalMesh`；本项目不引入 OCCT，因此借鉴其“按面独立网格化”的思路，而不是复制 IFC 解析器。

**修复**：`step_io.cpp` 对 `CYLINDRICAL_SURFACE` 且单环、u 跨度约 2π 的面，直接用参数域矩形网格（`nu≈70`、`nv≈6`）生成三角形并按 `ADVANCED_FACE` 朝向翻转绕序；不再依赖 UV 耳切。孔壁三角形从 3 增至 980，体积从 54.8 mm³ 回到合理的 46.0 mm³。

**验证**：新增“圆柱孔壁实际生成足够三角形”断言；`./build_mingw.sh` 与 `-DPCB_ENABLE_IMGUI=OFF` 均 **192 / 192**；实拍 `gui_shots_step/shot_user_texture.png`（斜视）与 `shot_step_front.png`（正视）均可见完整孔壁，无锥面汇聚。

### 3.18 交接文档与 GitHub Release v1.0.0（2026-12-01）

- `HANDOVER.md` 已重写为 `main` 分支接手入口：项目定位、功能快照、Git/Release 状态、一键复现、验证、已知限制、下一步建议、关键文件索引。
- `main` 已推送：`1bc6379..b7dddc5` → `origin/main`。
- Release **v1.0.0**：https://github.com/hwq-git/pcb_case_tool/releases/tag/v1.0.0
  - `pcb_case_tool_gpu_v1.0.0.zip`：硬件加速版，不含 Mesa `opengl32.dll`，用系统 OpenGL 3.3 Core。
  - `pcb_case_tool_software_v1.0.0.zip`：软件渲染版，附带 Mesa `opengl32.dll` + `GALLIUM_DRIVER=llvmpipe`。
  - 两包均含 exe、三个运行时 DLL、`config.ini`、演示模型、M3 STEP 夹具、`run.sh` / `.bat` 与 `README.txt`。
- `release/` 已加入 `.gitignore`；打包通过本地 Python zipfile + GitHub REST API 上传（本机无 `gh` CLI）。

### 3.19 STEP 跨接缝圆锥面缺面修复（2026-12-02，编译 + 193 自检 + 三视角 GUI 实拍通过）

**现象**：用户再次打开 `D:/Backup/Downloads/M3.step` 并转到背面时，一个圆锥倒角处出现黑色三角缺口（正面/默认视角不易察觉）。

**根因**：`resolveLoopUV` 用共享三维边缓存投影到参数域时，以“上一个点的 u”作为 `surfaceInverse` 的 2π 分支提示。跨接缝的圆锥面（面 213）三个边分别落在 u≈0 与 u≈2π 两侧，`out` 里的 u 序列在 0 与 6.28 间来回跳；耳切把同一块参数区域算了两次，44 个三角形中 31 个法线朝内，被 `GL_CULL_FACE` 剔除。

| 修复 | 实现 |
|---|---|
| 参数域 u 展开 | 新增 `unwrapLoopU`：每点与前一点的 u 差值按 `angleDelta` 归一到 ±π，使跨接缝的边落在连续分支；闭合点相差 2π 时也正确去重 |
| 回归断言 | 自检新增“外表面朝内三角形 = 0”（修复前 31，修复后 0；孔壁的 980 个朝内三角形按半径 1.7 排除）；总数 192 → 193 |
| 背面实拍 | `gui_capture.py` 新增 `step_back` 场景（拖动约 -390px 转到背面），输出 `gui_shots_step_back/shot_step_back.png` |

**验证**：主构建与 `-DPCB_ENABLE_IMGUI=OFF` 均 **193 / 193**；三个视角截图均无三角缺口；体积 44.9 → 47.2 mm³（更接近实体理论体积）。

**踩坑**：先怀疑背面剔除开关或单面绕序，实际是**参数域接缝展开**问题——判断依据是统计“每个面三角形法线相对实体中心朝内/朝外”，单个面 31/44 朝内而其它面全部朝外，直接锁定该面；比肉眼看截图可靠。

### 3.20 Release v1.0.1 与依赖审计（2026-12-02）

**现象**：v1.0.0 的两个 zip 只带了 `glew32/glfw3/zlib1`，漏了 `libgcc_s_seh-1.dll`、`libstdc++-6.dll`、`libwinpthread-1.dll`；软件渲染版还漏了 Mesa 的整条依赖链（`libgallium_wgl.dll` → `libLLVM-23.dll` 等）。在未装 MSYS2 的机器上会启动失败。

| 版本 | 随包 DLL 闭包 | zip 大小 |
|---|---|---|
| 硬件加速版 | glew32 / glfw3 / zlib1 + MinGW C++ 运行时 3 个（共 6 个 DLL） | 2.3 MB |
| 软件渲染版 | 上述 6 个 + Mesa `opengl32.dll` 及 11 个依赖 DLL（共 18 个 DLL） | 53.8 MB |

**验证**：`objdump -p` 递归扫描两个包内所有 DLL 的导入表，缺失依赖均为 0；用干净 PATH（仅 `C:\Windows\System32;C:\Windows`，无 MSYS2）启动软件版，`gui_shots_step_back/shot_release_software_clean_path.png` 正常渲染 M3 螺母。GPU 版刻意不附 Mesa `opengl32.dll`，使用系统 OpenGL 3.3 Core。

**踩坑**：`git push` 在本机走 schannel 会 TLS 握手失败；`git -c http.sslBackend=openssl push origin main` 可正常推送，凭据由 Git Credential Manager 提供。

### 3.21 USD 导出与网格处理改进（2026-12-02，分支 `dev/vdb-usd-mesh-opt`，206 项自检 + GUI 实拍通过）

**背景**：用户要求阅读 OpenVDB / OpenUSD、MeshLab / meshoptimizer / Fast Quadric Mesh Simplification，检查支持面并尽可能补导出、优化网格处理。

#### USD 导出（已落地）
- `ext_common.cpp`：新增 `crc32Bytes` 与 `writeZipStore`，按 USDZ 规范写 **Store（不压缩）** ZIP、每个条目数据起点 **64 字节对齐**。
- `usdz_io.cpp`：新增 `saveUSDA` / `saveUSDZ`，写 `#usda 1.0` + `upAxis="Y"` / `metersPerUnit=1` + `points/normals/faceVertexCounts/faceVertexIndices`，有 UV 时写 `primvars:st`；USDA 文件作为 USDZ 第一条目。
- `mesh_io.cpp`：`.usda` / `.usd` / `.usdz` 加入写出分派、扩展列表与保存过滤器（12 读 / 9 写）。
- 自检 13 项：往返面数/包围盒、头部元数据、ZIP 第一条目与 64 字节对齐、空网格拒绝；GUI 实拍 `gui_shots_usd/shot_user_texture.png` 显示导出的 M3 螺母 USDZ 可正常打开（2623 面）。

#### VDB 导出（本次不做，结论明确）
- 现有 `loadVDB` 是把 leaf 体素直接展开为立方体外表面，不是 marching cubes 等值面；官方 OpenVDB 可读文件还需要完整的 GridDescriptor→root→internal→leaf 树编码、level-set 背景/narrow-band 语义与转换矩阵。
- 本机无 OpenVDB 库可交叉验证；手写“自产自销”文件只能被本项目读回，不能称为合规 VDB 导出，故保持只读。若以后要支持，推荐链接 OpenVDB 官方库（或先实现 Tree4 根/内部节点编码 + 官方样例验证）。

#### 网格处理（已落地）
- **简化颜色 bug**：`simplifyMesh` 原先把体素簇 ID 当原始顶点索引取颜色；改为取原三角形 3 个顶点色均值。
- **保边界简化**：参考 MeshLab / meshoptimizer 的 border 概念，开放边端点单独聚类、不与内部顶点合并；圆环柱删顶环后简化，内孔半径仍 >1.4。
- **角度加权法线**：新增 `computeNormalsAngleWeighted`，按顶点夹角加权邻面法线，比面积加权对细长三角形更稳定。
- **显式补洞**：新增 `fillMeshHoles(m,maxHoleEdges)`，开放边串环 → `ext::triangulatePolygon` → 方向校正 → 补面后重算法线。**默认不调用**，避免填掉 case_builder 的安装孔；修复了闭合边漏计入导致四边形孔只补一个三角形的 bug。
- 自检新增 3 项（颜色/保边界/角度法线）+ 2 项（补洞上限过滤与闭合）；总数 193 → 206。

**踩坑**：ZIP local header 的数据起点要用 extra field 补齐才能满足 USDZ 64 字节对齐；补洞环遍历时闭合边必须计入 loop，否则四边形孔会少补一个三角形。

### 3.22 Release v1.0.2（2026-12-02，含 USD 导出 / 网格处理 / 检测脚本）

`dev/vdb-usd-mesh-opt` 已快进合并到 `main`，并创建 Release **v1.0.2**：
https://github.com/hwq-git/pcb_case_tool/releases/tag/v1.0.2

| 包 | 内容 | 大小 |
|---|---|---|
| `pcb_case_tool_gpu_v1.0.2.zip` | 系统 OpenGL 3.3 Core，6 个 DLL | 2.3 MB |
| `pcb_case_tool_software_v1.0.2.zip` | Mesa llvmpipe + 11 个依赖 DLL，共 18 个 DLL | 53.8 MB |

两包的 `pcb_case.exe` 均为 206 项自检通过的最新构建；用 `objdump -p` 递归扫描，缺失依赖为 0，zip 完整性 OK。README 更新为 v1.0.2、206 项自检与 USD 导出 / 网格处理新增项。`full_check.py` 随源码进入 GitHub tag，用于复跑全功能与资源检测。

---

## 4. 未完成 / 已知限制


### 3.23 宣称-实现对齐与产品化批次（2026-12-03，226+ 项自检 + GUI 实拍通过）

**背景**：对 README / TUTORIAL / 源码做交叉审计，发现 4 处「文档宣称了、代码没做到」以及若干格式健壮性缺口，逐条修复并配回归断言。

| 修复 | 实现 | 验证 |
|---|---|---|
| `.usd` 只能写不能读 | `mesh_io.cpp` 增加 `usd` 分派与扩展名/过滤器；`usdz_io.cpp` 识别 `PXR-USDC` crate 魔数并明确报错 | 文本 `.usd` 往返 2 面；crate 文件被拒绝且 err 含 crate |
| `hole` 第三个参数（孔径）被忽略 | `case_builder.cpp` 逐孔 `rIn = h.d/2`，缺省回退全局 `post_hole_r` | 孔内半径 1.6（非 1.0）、0.25、回退 1.0 三条断言 |
| 另存为选 USD 会静默写出 `.stl` | 保存过滤器与默认后缀共用 `kSaveFormats` 一张表，`file_dialog.cpp` 不再写死 6 项 | 过滤器/后缀同为 8 项且末两项为 USDA/USDZ |
| STEP 未支持曲面静默丢面 | 统计未支持曲面/无边界/环失败面数，写入 `lastLoadWarning()`，HUD 黄字显示 | B 样条 STEP 报「未导入」；完整 STEP 无警告 |
| 切片内孔壳偏移方向反了 | 嵌套深度奇偶判定孔环，`offsetPath` 支持 `isHole` 反向 | 圆管外 9.8 / 内 5.2（不再是 4.8） |
| 顶盖是一整块平板 | 加 0.8×1.2mm 定位唇边；分件导出时顶盖平移落到打印床 | 唇边高度与 4 段几何断言；导出 minY≈0 |
| STEP 不读单位 | `stepUnitToMM()`：SI_UNIT 前缀与 INCH/FOOT/MIL 换算 | 英制夹具按 25.4 放大 |
| STEP 装配不应用变换 | 明确提示「装配体，相对位置未应用」，不假装正确 | 夹具触发警告 |
| FBX 只应用直接父级 | 沿父链累乘 Lcl，带环保护（反序匹配会把父子互相回指） | 父 +10、子 +5 → x=15 |
| 文档数字漂移 | `pcb_case --formats` 输出真实格式表；`tools/check_docs.py` 校验格式数/自检项/配置份数/界面文案 | 17 项检查通过 |

**产品化**：`connectors.h/cpp` 内置 8 种连接器面板尺寸（usb_c/usb_a/micro_usb/mini_usb/hdmi/rj45/dc5521/db9），`connector = 型号, 面, u, v` + `connector_tol`；越界与未知型号直接报错。`export_original_coords = 1` 保留导入模型原始坐标。CI 增加 GitHub Actions（UCRT64 构建 + selftest + ImGui 关闭构建 + 文档校验）。

**踩坑**：FBX 父链回溯里为兼容「父子反序写法」而做的反向查找，会在正常文件上把子→父边当成父→子，形成环并累乘 32 层（15 → 240）。父链只沿一个方向走，环保护用 visited 集合。

### 3.24 STEP 装配变换（2026-12-03，230 项自检）

**背景**：上一批次只对装配体报警「相对位置未应用」。本轮真正实现变换应用，并把方向判断做成标准路径而不是猜参数顺序。

| 项 | 实现 | 验证 |
|---|---|---|
| 变换矩阵 | `ITEM_DEFINED_TRANSFORMATION` → 子→父 = `P1 * P2^-1`（item1 在父坐标系、item2 在子坐标系），与 OCCT `STEPControl_ActorRead` 一致 | `ext_assembly.step` 子件从 0 移到 x=10..11 |
| 父子判定 | `CDSR → PRODUCT_DEFINITION_SHAPE → NEXT_ASSEMBLY_USAGE_OCCURRENCE`；NAUO 属性顺序 relating(父)=args[3]、related(子)=args[4] | 完整链夹具三向断言 |
| 顺序反转 | 若 rep_1 实为父件（OCCT 的 SRRReversed），取矩阵逆 | `ext_assembly_rev.step` 仍在 x=10..11 |
| 缺 NAUO | 按 STEP 默认 `rep_1=零件 / rep_2=装配` 推断，并在 HUD 明确提示「方向是推断的」 | `ext_assembly_plain.step` 断言警告含「推断」 |
| 多级装配 | rep 图从根（只做父不做子）向下累乘，带环保护 | 由累乘代码覆盖，尚无多级夹具 |
| 未覆盖 | `CARTESIAN_TRANSFORMATION_OPERATOR_3D`、`MAPPED_ITEM` 计数后提示，不假装成功 | 代码路径 + 警告文案 |

**CI**：首次真实 runner 运行暴露两处问题——① 文档校验步骤在 UCRT64 之外运行 exe 缺少 DLL；② 终端默认 cp1252 编码打印中文抛 `UnicodeEncodeError`。分别用 PATH 注入与 `reconfigure(encoding='utf-8')` 修掉。构建 + 双自检在 Actions 上全绿。

**自检**：226 → 230（装配三项 + 缺 NAUO 警告一项）。

### 3.25 真实 SolidWorks 装配体验证（2026-12-03，235 项自检）

**背景**：3.24 的装配方向只用自写夹具验证过，夹具和解析器出自同一套理解，无法自证。本轮找真实导出文件回灌，一次暴露 5 个夹具永远测不出的缺陷。

**样本来源**：本机无 SolidWorks / FreeCAD / CATIA。改为从 GitHub 拉社区上传的真实 SW 导出文件——`tools/fetch_real_samples.py` 下载 `sw_wobble.step`（SolidWorks 2019，英寸单位，6 个铆钉实例，约 1.1MB），**不入库**（体积 + 第三方版权），自检检测不到就打印「[跳过]」。另人工验过 SW2015 单件 `um_1159.step`、EUCLID 1998 `linkrods.step` / `screw.step`、SW2025 仅结构 `sw_fidget.step`。

| # | 缺陷（真实文件才暴露） | 根因 | 修复 |
|---|---|---|---|
| 1 | 三个真实 SW 文件全部「未找到可三角化的曲面」 | **SW 完全不写 PCURVE**，边曲线只有三维 `LINE` / `CIRCLE` / `B_SPLINE_CURVE_WITH_KNOTS` | 新增 `CurveGeom3` / `parseCurveGeom3` / `evalBSpline3D` / `sampleCurve3D`：无 PCURVE 时直接采三维曲线再反投影到参数域 |
| 2 | 单位不生效（wobble 出 14.24 而非 361.8mm） | `CONVERSION_BASED_UNIT` 匹配对空格敏感（SW 写 `SI_UNIT ( $, .METRE. )`），且 SI 分支先返回 | `stepUnitToMM()` 去全部空白后匹配，**英制优先**，SI 分支要求窗口内出现 `LENGTH_UNIT` |
| 3 | `applied=0`，装配变换全部未匹配 | `subEntityArgs()` 要求 `NAME(` 无空格，SW 写 `REPRESENTATION_RELATIONSHIP (`；且新旧实体名互为前缀 | 改完整标识符边界匹配 + 容忍括号前空格 |
| 4 | `faces=0`，变换作用不到几何 | SW 把面放在独立的 `ADVANCED_BREP_SHAPE_REPRESENTATION`，装配图连的是空 `SHAPE_REPRESENTATION`；且 `SHAPE_REPRESENTATION_RELATIONSHIP` 只有简单实体形式，原解析只认 `_WITH_TRANSFORMATION` | 新增第 5b 步**别名传播**（沿无变换 SRR 把变换扩散到带面的 rep）+ 支持简单实体形式 |
| 5 | 实例半径对、角度错（(-36.1,13.5,71.4) vs 真值 (0,-13.5,-80)） | rep 顺序反转分支里多做了一次 `rigidInverse`，实际算的是 `P2·P1⁻¹` | 删掉二次取逆：`P1·P2⁻¹` 本身就是子→父 |

**交叉核对**：用 Python 独立实现 4 种候选公式（`P1·P2⁻¹` / `P2·P1⁻¹` / 各自取逆）与文件中 11 个装配坐标原点比对，`P1·P2⁻¹` **10/10 精确相等**，其余三种全部不符——不是「看起来对」，是逐个数值对上。

**顺带补齐**：球面 `SPHERICAL_SURFACE`、环面 `TOROIDAL_SURFACE`（`surfacePoint` / `surfaceInverse` + 网格快捷路径）。wobble 缺面 71 → 13，三角形 9201 → **19907**。

**真实样本实测**（`--info`）：

| 文件 | 结果 |
|---|---|
| `sw_wobble.step`（SW2019 / INCH / 装配） | 19907 三角形，203.20×305.94×198.95mm，13 面未导入（全是 B 样条曲面） |
| `um_1159.step`（SW2015 / MM / 单件） | 1540 三角形，430 面未导入（B 样条 268 + 环解析失败 162） |
| `linkrods.step`（EUCLID 1998） | 4460 三角形，1 面未导入 |
| `screw.step`（EUCLID） | 1813 三角形，零警告 |
| `sw_fidget.step`（SW2025 仅结构） | 明确报错「只有装配结构，没有几何面」 |

**夹具修正**：`ext_assembly_rev.step` 的 IDT 方向原与真实文件相反，连带一条断言基于错误方向（「反转时取逆」）。两者一起改为「不取逆，子件仍在 +10」——真实文件证明顺序反转时不该再取逆。

**自检**：230 → **235**（真实文件专项 5 条，检测不到文件即「[跳过]」不失败）。

**新增错误分流**：0 个 `ADVANCED_FACE` → 「STEP 里没有几何面：只有装配结构…」；有面但全失败 → 报数量与支持列表。这两种以前都是同一句模糊提示。

### 3.26 B 样条曲面补全（2026-12-03，244 项自检）

**背景**：3.25 用真实文件回灌后，`um_1159.step` 仍缺面、`sw_wobble.step` 仍缺 13 面，缺口**全部是 `B_SPLINE_SURFACE`**。这是 STEP 里最后一块整类缺口，也是 SolidWorks 导出圆角、加强肋、管件时最常用的曲面类型，不补等于判了真实工业文件死刑。

**先纠正一个假象**：3.25 记录的 `um_1159.step`「430 面未导入」是因为当时只下到约 7MB（HTTP 截断），不是解析能力问题。完整 9.79MB 文件的真实缺口只有 **12 个 B 样条面**（254 张肋面里的末端窄条）。教训：**样本残缺会伪装成解析缺陷**，下完先核对字节数。

| 类别 | 改动 |
|---|---|
| 数据模型 | `ParamSurface` 新增 `kind==5`（B 样条）：`degU/degV/nU/nV/cp/w/knotU/knotV/u0/u1/v0/v1/uClosed/vClosed`，外加 `mutable lastUV`（反投影结果按面缓存，下一个求值点当种子） |
| 两种写法 | ① SolidWorks **简单实体** `B_SPLINE_SURFACE_WITH_KNOTS('', dU, dV, cps, …, uM, vM, uK, vK, …)` 13 参；② AP214 **复杂实体** `( BOUNDED_SURFACE() B_SPLINE_SURFACE(dU,dV,cps,…) B_SPLINE_SURFACE_WITH_KNOTS(uM,vM,uK,vK,…) RATIONAL_B_SPLINE_SURFACE(w) )`——度数与控制点在前者、节点在那 5 参形式、权重在后者，用 `subEntityArgs` 分别取出再拼 |
| 解析 | `parseNestedRefRows` / `parseNestedDoubleRows` 兼容 `((#1,#2),(#3,#4))` 嵌套与平铺两种写法；`assembleBSplineSurface` 做维数校验（`cu = knotU.size()-degU-1`）、控制网 3 种形状（正常 / 转置 / 平铺）、权重同向对齐、节点区间取 `u0=knotU[degU]` / `u1=knotU[cu]` |
| NURBS 求值 | 严格照 NURBS Book **A2.2**（`basisFuns`，局部数组 `Nloc/left/right`，最后搬到 `span-p+j`）与 **A2.3**（`basisDerivs`，降阶基函数差分求导）；有理形式 `S = ΣΣ N_iN_j w_ij P_ij / ΣΣ N_iN_j w_ij`，导数走商法则。`bu==0 && bv==0` 的支集外控制点直接跳过 |
| 反投影 | 阻尼高斯-牛顿（`lambda = 1e-9*(aa+bb)+1e-18`）+ **回溯线搜索**（步长折半直到残差下降）+ 粗网格换种子（2 轮）。**不能硬夹边界**：夹了会把解卡在角点 `uv=(1,0)`，残差 285mm 永远不降 |
| 秩 1 退化检测 | `um_1159` 末端肋面是 0.5mm 宽 × 285mm 长的窄带，u/v 方向近乎平行，Jacobian 秩 1 → 反投影有无穷多解，密集网格最近距离 0.044mm 但参数解不唯一。判据：uv 环映回三维的面积 `areaUV` 与真实边界面积 `areaXYZ` 比值不在 **[0.75, 1.5]** 即判退化 |
| 三维兜底 | 退化面放弃参数域，走 `resolveLoopXYZEdges`（复用 `CurveCache` 保证与相邻面顶点点对点重合）→ Newell 法求平面法线 → 投影最佳拟合平面 → 耳切 → 索引版 `bridgeHolesIdx` 接内环 |
| 客观判据 | 加 `--info` 的**有符号体积** `INFO_VOLUME`（散度定理 `vol += dot(p0, cross(p1,p2))/6`）。曾试过开口边统计，连已知完好的螺母都是 1797~1024 且随容差乱跳（T 型接缝干扰），无判别力，已删 |
| 夹具 | 新增 `step_bspline.step`：同一块 10×10 方片写成两个面——`#31` 简单实体、`#63` 复杂实体（带 `RATIONAL_B_SPLINE_SURFACE` 权重），沿 +X 平移 20。CI 拿不到真实文件也能覆盖两条解析路径 |
| 诊断开关 | `STEP_DEBUG`（打印）、`STEP_NO_BSPLINE`（A/B 对比时禁用 B 样条，用来量化“到底补回了多少”） |

**实测对比**（`--info`）：

| 文件 | 补全前 | 补全后 |
|---|---|---|
| `um_1159.step` | 255624 三角形 / 12 面未导入 | **256290** 三角形 / **零警告** / 42.3×214.8×**320**mm / 体积 **95864.6**mm³ |
| `sw_wobble.step` | 19907 三角形 / 13 面未导入 | **20418** 三角形 / **零警告** / 203.20×305.94×198.95mm |
| `step_brep_m3.step`（回归） | 2623 三角形 / 47.40mm³ | 不变 |

**A/B 量化**：`STEP_NO_BSPLINE=1` 下 `um_1159` 体积 90484.22 → 95864.60（**+5380mm³**，正好约等于 12 条 0.5×285mm 肋）；`wobble` 仅 +365（毫米级圆角片）。数字对得上说明补的是真几何，不是「三角形变多了」。

**GUI 实拍**（人工）：`gui_shots_bspline/shot_step_front.png` —— 细长管件 + 端部块体连续闭合，无破洞、无外翻尖刺；`gui_shots_bspline/shot_wobble.png` 为同轮重拍的装配体。**25 万面必须给 `PCB_CAPTURE_WAIT=120`**：GUI 还要跑显示简化（256290→17559），8 秒和 35 秒都只能拍到空白窗口。

**自检**：235 → **244**（`step_bspline.step` 4 条 + `um_1159` 5 条；后者缺文件时「[跳过]」）。

### 4.1 提过的待办（本轮结清 6/7，详见 3.6）

| 项 | 状态 | 备注 |
|---|---|---|
| 窗口内状态栏 / 文字提示 | ✅ 已实现 | GDI 文字纹理 HUD，控制台输出同时保留 |
| 顶盖 / 底盒分件导出 | ✅ 已实现 | `Shift+S` / `Shift+E`，STL 与 OBJ 都支持 |
| 圆形 / 异形开孔 | ✅ 已实现 | 轮廓条带化，多边形近似；**仍未引入 CSG** |
| 导入模型的导出 / 另存 | ✅ 已实现 | 导出用未简化原始网格；`Ctrl+S` 自选文件名 |
| OBJ 导出 | ✅ 已实现 | `saveOBJ` + `saveMeshAuto` |
| 多文件拖放 | ✅ 已实现 | 全部加载 + 并排 + 单件/全部切换 |
| **GUI 参数编辑** | ✅ 可选实现 | ImGui 面板按 I 打开；同时保留「改 ini → F5」，`-DPCB_ENABLE_IMGUI=OFF` 可完全移除 |

### 4.2 明确的技术边界（写进 README，改动需谨慎）

- 开孔必须完全位于墙面范围内（超界自动裁剪）；轮廓按竖直线截面取外包区间，**只适合凸轮廓**（凹多边形凹陷会被填平）
- 圆/椭圆孔是 `seg` 段**正多边形近似**，不是数学圆弧曲面；分段墙在相邻条带间仍有少量共面/内部重叠面，介意需 Meshmixer / Netfabb 修复
- `keycap` 是四棱台近似，**无圆角、无碗形顶面**
- 安装柱只能是固定圆柱 / 圆环柱，不支持异形
- 查看器**UI 不编辑导入的网格**：无选择、无变换、无测量；`fillMeshHoles` / `computeNormalsAngleWeighted` 目前是无头 API，补洞默认不调用、未接 UI 按钮
- 渲染是单方向光 Blinn-Phong：**支持顶点色 / MTL `Kd` / PLY uchar 颜色 / COFF / glTF `COLOR_0` / 基础色贴图（glTF 与 OBJ MTL）；不支持法线贴图 / 完整 MTL 材质**；STL 无颜色信息
- glTF 读取只处理三角形列表（mode=4）；**骨骼只还原静止姿态，不播动画、不做逐帧变形**；贴图只显示基础色，不读法线/粗糙度/自发光贴图 / 多场景；PLY 导出为 ASCII（载入支持 ASCII 与 binary_little_endian）
- 简化阈值默认 40000，现为 `ModelManager` 构造参数（`main.cpp` 传入），不再硬编码在 `main.cpp`；简化结果**仅用于显示**。
- 五种新格式中 **USDZ / USDA / USD 已可读写**（USDC 仍明确报错），FBX / DAE / STEP / VDB 只读：FBX 限 7.x 静态网格，DAE 限常见几何与简单材质，STEP 支持 PLANE / CYLINDRICAL_SURFACE / CONICAL_SURFACE / SPHERICAL_SURFACE / TOROIDAL_SURFACE / **B_SPLINE_SURFACE（含 NURBS 权重，简单实体与 AP214 复杂实体两种写法）** + 内孔，边曲线优先 PCURVE、缺失时采三维曲线，装配应用 `ITEM_DEFINED_TRANSFORMATION`（见 3.24 / 3.25 / 3.26），`BEZIER_SURFACE` 仍跳过，VDB 输出体素立方体表面（不做等值面、blosc 不支持）。导出格式为 STL / OBJ / PLY / OFF / GLB / glTF / USDA / USD / USDZ；VDB 导出暂未实现，原因见 3.21。
- **B 样条退化面走三维兜底，不做参数域细分**：秩 1 窄带（`um_1159` 的 0.5mm 肋）没法反投影，直接按边界与最佳拟合平面耳切，所以这些面是平的、不随真实曲面起伏。视觉上无感（本来就近乎平），但如果将来要出高精度 STL 做公差分析，需要补一层按曲率/弦高细分的参数域网格。
- HUD 依赖 Windows GDI（`gdi32`）与 comdlg32（`file_dialog.cpp` 有非 Windows 的空实现，但GL 主程序本就只跑 Windows）
- 软件渲染，百万三角形级仍会慢；PCB 场景（几百到几千面）流畅
- **切片是实用子集而非完整切片器**：轮廓缝合依赖截面线段端点精确重合，自相交/非流形网格会得到错误轮廓；偏移用角平分线法，尖角会限幅。无回抽 / 多材料 / 支撑 / 桥接；填充为单向光栅，层间不交替角度。G-code 是可打印的几何骨架，生产前建议在专业切片软件里核对参数。SVG/DXF 是尽力实现，失败只报错不影响 G-code。

### 4.3 工程债

- ✅ **回归自检已沉淀**：`selftest.cpp` 纳入仓库，`build_mingw.sh` 每次编译自动运行，失败即中断构建。
- ✅ **GUI 实拍脚本已沉淀**：`gui_capture.py` 可一键重生成截图，不再靠手工截屏。
- ✅ `main.cpp` 已分层：加载/导出分派 → `mesh_io.cpp`，新格式 → `ply_off_io.cpp` / `gltf_io.cpp`，模型管理 → `model_manager.cpp`；`main.cpp` 只留渲染与交互（含 ImGui 事件转发）。
- ✅ ImGui 为可选依赖：`third_party/imgui/` vendored，中文字体依赖 `C:/Windows/Fonts/simhei.ttf`（缺失时退回内置字形）。
- ✅ 切片引擎零图形依赖，纳入 `CORE_SOURCES`；自检 21 项专项覆盖求交/闭环/层高/内孔/G-code/SVG/DXF。
- 临时测试产物 `selftest_slice.*` / `slice_output.*` / `tmp_*` 已加入 `.gitignore`。
- ✅ **CI 已落地**：GitHub Actions（windows-latest + UCRT64）跑构建 + 自检 + no-ImGui 构建 + 文档校验，`1ee0635` 双绿；仍无单元测试框架（自检是单文件断言式，够用但不是框架）。
- ✅ 已用 `-DPCB_ENABLE_IMGUI=OFF` 重建并跑 206 项自检（含蒙皮、贴图、STEP B-rep 与 USD 导出专项），全绿，exe 正常生成。
- 旧预览图（`preview_sphere.png` 等）是改动前的快照，不含新状态栏；新预览图由实拍脚本生成。
- 文档与代码同步靠人工。

---

## 5. 踩过的坑（不要再排查一遍）

| 现象 | 根因 | 修复 / 提交 |
|---|---|---|
| 某些墙整面消失、只剩竖直细线 | `addBox` 的 -Z 面绕序反了，被 `GL_CULL_FACE` 剔除；`addCylinder` 顶/底盖同样 | 反转顶点顺序；遍历三角形比对 `cross(b-a,c-a)` 与声明法线，全部 `bad=0` |
| 球体两极三角面异常 | 极点顶点重合产生零面积退化面 | 极点圈只生成一半三角形 |
| 中文路径模型报「没有面定义」「未识别 STL」 | GLFW 给 UTF-8 路径，Windows 窄字符 `ifstream` 按 GBK 解释，文件根本没打开 | `MultiByteToWideChar(CP_UTF8)` → 宽字符路径；`5907278` |
| 控制台 `鍔犺浇澶辫触` 乱码 | UTF-8 中文被 GBK 终端解码 | `SetConsoleOutputCP(CP_UTF8)`；`3b3918a` |
| 拖入模型后与外壳叠加显示 | 查看模式未隔离默认几何 | `gUserLoaded` 时只画模型，相机以模型取景；`48c9636` |
| 改了代码却一直跑旧版本 | `cp ... \|\| true` 在 exe 被占用时静默失败 | 去掉吞错误写法；`48c9636` |
| 拖入 `.obj` 报「未识别格式」 | `.obj` 也是 C++ 编译目标文件扩展名，用户拖了 `build/` 里的二进制产物 | 报错区分「无面定义」与「面索引越界」，并明确提示；`3b3918a` |
| 简化后模型出现暗斑 | 聚类后用平滑法线，8.8% 面法线与面朝向夹角 >90° | 改逐面法线（每三角形 3 个独立顶点） |
| GUI 截图上下翻转 | `GetDIBits` 用 `biHeight=-h` 时 buf 首行已是屏幕顶行，又做了翻转 | 正序写 PNG |
| 模拟拖放无效却误判「程序没修好」 | `DROPFILES` 结构构造错误 | 必须 `pFiles=20, pt, fNC, fWide=1` + UTF-16LE 路径双 NUL 结尾 |
| `Window creation failed` 黑屏 | Mesa 走 ZINK/Vulkan 后端 | `GALLIUM_DRIVER=llvmpipe`，必须用 `run.sh` |
| HUD 状态栏整片不显示（3D 正常） | 主循环开着 `GL_CULL_FACE`，屏幕空间 quad 是顺时针绕序，被背面剔除 | `Hud::render` 里 `glDisable(GL_CULL_FACE)`，绘制完恢复 |
| C++11 编译不过 `Panel{...}` | 带默认成员初始化器（NSDMI）的类型在 C++11 不是聚合体 | 用工厂 lambda 逐字段赋值，不要为此升级 C++ 标准 |
| GDI 文字纹理全透明 | GDI 在 32bpp DIB 上只写 RGB，不写 alpha 通道 | 绘制完遍历像素把 alpha 统一置 255，面板整块不透明、面板外不画 quad |
| 自检误报「非开孔区仍为实心」 | 射线交点恰好落在 lo/hi 厚度边界，被 ±0.02 内缩判据排除 | 边界命中改为包含端点 |
| 自检误报「平板没有斜面孔壁」 | 平板孔壁法线在 XZ 平面内，不含 Y 分量 | 斜面判据改为「≥2 个非零法线分量」 |
| 自检残留 `selftest_中文.obj` | 文件用宽字符 API 创建，却用 CRT `std::remove`（按 GBK 解释 UTF-8 路径）删除，删不掉 | `selftest.cpp` 加 `removeFile()`，Windows 下走 `DeleteFileW` |
| 另存为自动化改不了文件名 | comdlg32 有内部文件名缓存，`SetWindowTextW(Edit)` 不同步；新式对话框还可能没有 Edit 子控件 | 把完整路径放剪贴板，用 `Ctrl+V` + Enter |
| 模拟快捷键不生效 | GLFW 从 `GetKeyState` 读修饰键，`PostMessage` 不改变全局按键状态 | 用 `keybd_event` 真实按下 Ctrl / Shift |
| `#RRGGBB` 配置读出来总是默认色 | `loadConfig` 用 `find_first_of("#;")` 去注释，把颜色值也截掉 | `case_builder.cpp`：后随 6 位十六进制的 `#` 不视为注释 |
| C 键切换后颜色无变化（非彩色模型） | 该网格没有自带颜色，`uUseVertexColor=0` 与 `=1` 都回退到统一色 | 预期行为；用 `test_color_model.obj` / `test_vertex_color.obj` 验证 |
| ImGui 初始化段错误（`ImGui_ImplGlfw_InstallCallbacks`） | 本机 `glfw3.dll` 与后端自动安装回调路径不兼容 | `install_callbacks=false`，由 `main.cpp` 的 GLFW 回调显式转发 `onKey/onChar/onMouse/onCursor/onScroll` |
| ImGui 初始化断言 `PrevWndProc != nullptr` | 把 `glfwGetWin32Window()` 得到的 HWND 当成 `GLFWwindow*` 传给 `UiPanel::init` | 传 `GLFWwindow*` 本身，后端自己取 HWND |
| PLY 载入报「面索引类型无法识别」 | 头部 `property list uchar int vertex_indices` 解析时把 `uchar` 当成属性名，`int` 当成计数类型 | `t=="list"` 时，`a` 是计数类型、下一 token 才是索引类型 |
| glTF data URI 载入报 JSON 解析失败，位置在 `"bufferViews"` 前 | `saveGLTF` 替换 buffers 对象时多写了一个 `]` | 替换到 `}` 为止，保留原有的 `]` 关闭数组 |
| 小模型简化测试失败 | `simplifyMesh` 最小体素网格为 8，低面数模型聚类后不会降面 | 自检改用生成的椭球（>20 面）验证「显示简化 / 导出原始」分离 |
| 简化后颜色取错 | `simplifyMesh` 把体素簇 ID 当原始顶点索引取 `src.col` | 改为取原三角形 3 个顶点色均值，自检用「1000+顶点索引」色值区分 |
| 四边形孔只补出一个三角形 | 补洞环遍历时闭合边没有计入 `loop`，4 边环被当成 3 边 | 闭合边也 push 到 loop 后再耳切；补洞后开放边必须归零 |
| USDZ 导入端报 ZIP 结构错误 | local header 数据起点未按 64 字节对齐；用 Deflate 也不合规 | 写 Store ZIP，用 local extra field 补齐到 64 字节，USDA 作第一条目 |
| `git push` 一直 TLS 握手失败 | 本机 schannel 与 OpenSSL/HTTP2 组合不稳定 | `git -c http.version=HTTP/1.1 -c http.sslBackend=openssl push <token-url> main`；用 GitHub API 核验远端 SHA |
| 真实 SolidWorks 文件全部「未找到可三角化的曲面」 | SW **完全不写 PCURVE**，边曲线只有三维形式 | 新增 `sampleCurve3D`：无 PCURVE 时直接采样三维 LINE / CIRCLE / B 样条再反投影 |
| 英寸文件量出来是毫米的 1/25.4 | 单位实体写作 `SI_UNIT ( $, .METRE. )`（括号前有空格），且 SI 分支先返回，毫米赢过英寸 | `stepUnitToMM()` 去空白匹配 + 英制优先 + SI 要求窗口内有 `LENGTH_UNIT` |
| 装配变换 `applied=0` | `subEntityArgs()` 硬要求 `NAME(`，SW 写 `REPRESENTATION_RELATIONSHIP (`；且新名是旧名前缀 | 完整标识符边界匹配 + 跳过括号前空白 |
| 变换能匹配但 `faces=0` | SW 把面放在单独的 `ADVANCED_BREP_SHAPE_REPRESENTATION`，装配图连的是空 `SHAPE_REPRESENTATION`；`SHAPE_REPRESENTATION_RELATIONSHIP` 还有无变换的简单实体形式 | 沿别名图传播变换；`repRelationship()` 支持简单实体 |
| 实例半径对、角度错 | rep 顺序反转分支多做一次 `rigidInverse`，算成 `P2·P1⁻¹` | 删除二次取逆；用 Python 独立比对 4 种公式，`P1·P2⁻¹` 10/10 相等 |
| GUI 截图仍是旧文案 | `gui_capture.py` 跑根目录旧 exe，`build/` 才是新版 | 先 `cp build/pcb_case.exe ./pcb_case.exe` 再实拍 |
| B 样条面求值处处失败、`\|dS/du\| = 0` | `basisFuns` 把局部基函数索引当全局用（`N[span-r] = …`），基函数之和 ≠ 1 | 照 NURBS Book A2.2 用 `Nloc/left/right` 局部数组，循环结束再统一搬到 `span-p+j` |
| 反投影残差恒为 285mm / 6mm，迭代不收敛 | 对 uv 做硬夹边界，解被钉在角点 `uv=(1,0)`；窄带条件数又差 | 阻尼高斯-牛顿 + 回溯线搜索 + 粗网格换种子，**不夹边界** |
| 窄带面反投影稳定停在 5~6mm | 曲面本身秩 1 退化（u 宽 0.5mm 且与 v 平行），反投影无穷多解 | Python 独立实现确认后加退化检测（uv 面积 / 三维面积 ∈ [0.75,1.5]），退化面走三维兜底 |
| `um_1159.step` 报 430 面未导入 | 样本只下到 7MB（HTTP 截断），不是解析器问题 | 核对字节数与 `min_size`；完整文件真实缺口只有 12 面 |
| 开口边统计对网格质量毫无判别力 | T 型接缝（相邻面独立三角化）天然产生大量重复边，完好的螺母也是 1797 | 弃用，改**有符号体积**（散度定理），面错位或翻转会立刻把数字打离谱 |
| 25 万面 GUI 截图全白 | llvmpipe 首帧远慢于无头路径，GUI 还要跑显示简化 256290→17559 | `PCB_CAPTURE_WAIT=120`；8 秒、35 秒都只能拍到空窗 |

**排查思路上最有价值的两条**：
1. 路径编码问题用**对照实验**定位：同一文件 UTF-8 中文路径失败 / 复制到英文路径成功 → 与解析器无关。
2. 几何绕序问题用**无头自检**定位：遍历所有三角形算几何法线与顶点法线点积，负值即为错误面，比肉眼看截图可靠。

---

## 6. Git 历史

| 提交 | 内容 |
|---|---|
| `aafe3fe` | 基线：STL/OBJ 查看器 + PCB 外壳生成器（含绕序修复） |
| `1e55523` | 多种形状预设（球/椭球/键帽/笔记本面）+ 7 份示例配置 + 教程 |
| `3b3918a` | OBJ 加载诊断信息 + 控制台中文乱码修复 |
| `19d6a0d` | 添加 `test_model.obj` 测试模型 |
| `48c9636` | 查看模式隔离 + 构建脚本静默复制失败修复 |
| `5907278` | 中文路径加载修复 + 大模型自动简化 + 命令行打开模型 |
| `f11ea9c` | 添加项目状态与交接文档 PROJECT_STATUS.md |
| `4108443` | 补齐 HUD / 轮廓开孔 / 分件与 OBJ 导出 / 多文件拖放 / 另存为 / selftest 与实拍脚本 |
| `ee0c5a8` | 颜色渲染（OBJ 顶点色 / MTL Kd / ini 配色 / C 切换 / 97 项自检 / 实拍） |
| `c0821b6` | 为 `dev/next-stage` 添加 HANDOVER 交接文档 |
| `ab440cf` | 可选 ImGui 面板 + main.cpp 分层 + PLY/OFF/glTF/GLB 六格式支持 + 121 项自检 |
| `946feb5` / `f1ef23f` | 同步交接文档哈希 / 添加 `dev/next-stage` 变更说明（ImGui 源码清单与踩坑） |
| `dev/3d-slicing` | 3D 打印切片：层轮廓预览 + G-code/SVG/DXF 导出 + ImGui 切片参数区 + 142 项自检 + 实拍 |
| `acc8e43` | glTF/GLB CPU 蒙皮静止姿态 + 相机取景修复 + 3 项专项自检（145 项），两个用户模型 GUI 实拍可见 |
| `a484861` | 打开 3D 文件时显示贴图：glTF 基础色贴图 / OBJ+MTL `map_Kd` / 独立图片，vendored stb_image + GPU 分组绘制 + 12 项专项自检（157 项） |
| `557dde4` | 贴图颜色 / UV 修复：sRGB 上传、glTF 去掉多余 V 翻转、保留简化后的逐顶点 UV、URI 百分号解码（158 项） |
| `45cac05` | OBJ 贴图位置修复：缺 MTL 仍保留 vt 原始 UV、OBJ 的 V 方向独立处理（MTL + 独立贴图）、7 项专项自检（165 项） |
| `2710a8e` | 新增 FBX / DAE / STEP / USDZ / VDB 五种只读导入格式 + 公共底座（zlib/ZIP/XML/耳切）+ 13 项专项自检（178 项） |
| `5984a3c` | 修复 STEP B-rep 曲面与内孔导入（M3 六角螺母），新增 4 项专项自检（182 项） |
| `de4225e` | 修复 STEP 孔壁锥化，参考 assimp/tinygltf/IfcOpenShell 审计格式，新增 9 项专项自检（191 项） |
| `b8b5651` | 按 OCCT 面网格思路补齐圆柱孔壁，新增 1 项孔壁专项自检（192 项） |
| `cb006a6` | STEP 跨接缝圆锥面 u 展开修复 + 背面缺面断言 + `step_back` 实拍场景（193 项） |
| `ceae0b5` | 文档同步；随后 Release v1.0.1（补全两个包的 DLL 依赖闭包） |
| `24f17ae` | USD 导出（USDA/USDZ）+ CRC32/ZIP Store 写出 + 网格保边界简化/角度法线/补洞 + 13 项专项断言（206 项），原 dev 分支已并入 main |
| `75883d7` | dev 分支文档同步提交哈希 |
| `8509676` | `full_check.py`：206 项自检 + 18 GUI 场景 + CPU/RSS/句柄采样，自动产出检测报告 |
| `1054d84` | dev 分支合并到 main 后的文档同步 |
| `22bd51f` | Release v1.0.2 文档同步；两个包重编译并发布（依赖扫描缺失为 0） |
| `7cdc14a` | 应用 STEP 装配变换（`ITEM_DEFINED_TRANSFORMATION`）+ CI 文档校验修复（230 项） |
| `1ee0635` | 装配推断提示覆盖「NAUO 存在但与 rep 归属不一致」；CI 双绿 |

---

## 7. 可复用的验证手法

- **无头自检**：临时 cpp 直接 `#include "mesh.h"`，链接 `mesh.cpp case_builder.cpp`，检查三角形数、包围盒、绕序、STL 导出回读。放项目根目录，别放 `build/`。
- **绕序检查**：`dot(normalize(cross(b-a,c-a)), normalize(n)) < -0.1` 计数，必须为 0。
- **GUI 实拍**：`python gui_capture.py gui_shots`（ctypes 枚举窗口 → GDI `BitBlt`/`GetDIBits` → 纯 Python zlib 写 PNG，无 PIL），脚本会模拟按键、`WM_DROPFILES` 多文件拖放、另存为对话框。启动 exe 时要用**项目根目录的绝对路径**（DLL 都在那里）并设 `GALLIUM_DRIVER=llvmpipe`。
- **拖放模拟**：`PostMessageW(WM_DROPFILES=0x0233)` + `GlobalAlloc/GlobalLock`；ctypes 必须显式设 `restype/argtypes` 为 `c_void_p`，否则 64 位句柄被截断。
- **射线验证开孔**：Möller–Trumbore 求交，检查孔中心处厚度区间内无面、非开孔区有面（比肉眼看截图可靠）。
- **编译后一键回归**：`./build_mingw.sh` 会自动跑 `selftest.exe`（现 244 项）；也可单独跑 `./build/selftest.exe`。其中 5 项依赖真实 SolidWorks 样本，未下载时打印「[跳过]」不失败（`python tools/fetch_real_samples.py`）。
- **真实 CAD 文件回灌**：自写夹具和解析器出自同一套理解，测不出共同误解。拿真实导出器产出回灌（`./pcb_case.exe --info x.step` 看三角形/包围盒/丢面数），再用 Python 独立实现候选公式与文件真值逐个比对——本轮就是靠这个把「装配方向」从「看着对」变成「10/10 数值相等」。
- **全功能 + 资源检测**：`python full_check.py`（或 `--quick` 跳过 GUI）跑自检、18 个 GUI 场景与三类负载采样，报告落在 `test_reports/<时间戳>/report.md`；资源数据来自 Psapi/kernel32，不依赖 psutil。
- **蒙皮可见性验证**：合成带骨骼 glTF 断言关节矩阵生效且不重复施加节点变换；真实角色用 GUI 实拍确认（只看 HUD 面数不够 —— 顶点在绑定空间时面数照样正确）。
- **切片正确性验证**：无头切片盒体 / 圆管 / 球体，断言层数、轮廓闭合、even-odd 内孔不填充；G-code 断言指令齐全 + E 单调递增；`buildGCode` 不写文件便于直接比对字符串。
- **截图轮廓看不见时**：别急着改代码，先用 Python 解 PNG（zlib + 扫线）统计暖色像素或对比开关前后截图的差异字节数——本轮实际颜色是 RGB 237/201/95，肉眼淡但确实渲染了；同时确认截图时机在切片完成之后。
- **颜色链路验证**：无头自检检查 `#RRGGBB`/0..255 解析、MTL `Kd`、顶点色、合并补白、简化保色、OBJ 回读；
  GUI 用 `python gui_capture.py gui_shots_color color_case color_mtl color_vc` 拍彩色图与按 C 后的对照图，肉眼看是否真的变色。

---

## 8. 下一个会话的建议起点

1. 颜色渲染、可选 ImGui 面板、main.cpp 分层、九种格式写出、3D 打印切片、glTF/GLB 蒙皮静止姿态、基础色贴图、OBJ UV 修复、STEP B-rep 曲面导入、USD 导出与网格处理、STEP 装配变换（真实 SW 文件核对）、**B 样条曲面（两种写法 + NURBS 权重 + 退化面三维兜底）**均已落地；**244 项自检**与 GUI 实拍同步完成，CI 在 GitHub Actions 上双绿。
2. 若继续完善，按性价比排序：**B 样条参数域自适应网格**（现在退化面走三维兜底、是平的，按曲率/弦高细分才能出高精度 STL）、切片填充优化（层间交替角度 / 回抽 / 搭接）、凹轮廓（even-odd 多区间，不引入 CSG）、`BEZIER_SURFACE`、glTF 法线/粗糙度贴图与动画姿势。
3. **补更多导出器样本**：目前只有 SW 2019/2025 与 EUCLID 1998，FreeCAD / CATIA / NX / Creo / Inventor 全无样本，`P1·P2⁻¹` 的方向假设在其它写出器上仍未验证。扩充 `tools/fetch_real_samples.py` 是最高性价比的下一步。
4. ImGui 面板目前只改内存参数、不写回 ini；如需固化参数，可做「导出当前参数为新 ini」按钮。
5. 降级构建 `-DPCB_ENABLE_IMGUI=OFF` 已重跑自检并全绿（切片、蒙皮、贴图、STEP 解析与 USD 导出都不依赖 ImGui，已实测）。

**不要做的事**：不要把项目拉回「动画软件 / 编辑器」方向；不要为了「纯 C」推翻现有 C++11 代码；不要移除 `config.ini` + 快捷键替代方案；不要为圆形开孔贸然引入 CSG 库（轮廓条带化已经够用，破坏零外部几何依赖不划算）。

---

## 9. 文件索引

| 文件 | 作用 |
|---|---|
| `main.cpp` | 渲染循环、轨道相机、交互快捷键、GLFW 事件转发（加载/导出已拆出） |
| `mesh_io.h/cpp` | 12 格式读取 / 9 格式写出的统一分派、文件对话框过滤器文本 |
| `mesh_formats.h` / `ply_off_io.cpp` / `gltf_io.cpp` | PLY / OFF / glTF 2.0 / GLB 读写（无第三方几何库） |
| `ext_formats.h` / `ext_common.cpp` | 五种新格式接口（USD 可读写）、zlib 解压 / ZIP 读写 / CRC32 / XML / 三角化公共底座 |
| `fbx_io.cpp` / `dae_io.cpp` / `step_io.cpp` / `usdz_io.cpp` / `vdb_io.cpp` | FBX / COLLADA / STEP / OpenVDB 只读解析；USDZ-USDA 读写 |
| `ext_demo.fbx/.dae/.step/.usdz/.vdb` | 五种新格式的回归夹具（前四种为同一 1×1 平面，VDB 为 4 体素） |
| `step_brep_m3.step` / `step_bspline.step` | STEP 回归夹具：M3 六角螺母（PLANE + CYLINDRICAL）/ 同一方片的两种 B 样条写法 |
| `gui_shots_step/` / `gui_shots_bspline/` | GUI 实拍：孔壁修复前后 / B 样条补全后的管件与装配体 |
| `texture_io.h/cpp` / `third_party/stb/` | 图片解码（vendored stb_image）、基础色贴图应用；`test_texture.obj/.mtl/.png` 为测试资源 |
| `model_manager.h/cpp` | 模型列表、简化显示/原始导出、并排、切换、导出网格收集 |
| `ui_panel.h/cpp` | 可选 ImGui 参数面板（关闭时为 no-op） |
| `third_party/imgui/` | vendored ImGui v1.90.9 + GLFW/OpenGL3 后端 + MIT 许可 |
| `hud.h/cpp` | 窗口内状态栏 / 消息历史 / 帮助面板（GDI 文字纹理 + GL overlay） |
| `file_dialog.h/cpp` | Windows 原生打开 / 另存为对话框（UTF-8 ↔ UTF-16） |
| `mesh.h/cpp` | 网格结构（含可选 `col`）、几何图元、STL/OBJ 读写（顶点色 + MTL Kd）、保边界简化 / 角度法线 / 显式补洞 |
| `case_builder.h/cpp` | 配置解析（含 5 个颜色字段）、轮廓开孔、外壳与 5 种形状生成、分件生成 |
| `math3d.h` | `Vec3` / `Mat4`（复用自 `blackhole_simulation`） |
| `slicer.h/cpp` | 3D 切片引擎（三角-平面求交 / 轮廓缝合 / 外壳偏移 / 填充 / G-code·SVG·DXF / ini 解析） |
| `selftest.cpp` | **244 项**无头回归自检（含 21 项切片 + 3 项蒙皮 + 20 项贴图 + 4 项 STEP B-rep + 11 项格式/孔壁/接缝 + 16 项 USD/网格处理 + 4 项装配变换 + 4 项 B 样条夹具 + **5 项真实 SW 文件专项**，纳入 CMake 与构建脚本） |
| `tools/fetch_real_samples.py` | 下载真实 CAD 样本（`sw_wobble.step` SW2019 英寸装配 1.1MB、`um_1159.step` SW2015 单件 9.8MB）到项目根，不入库 |
| `tools/check_docs.py` | 文档-代码一致性校验（格式数、界面文案、自检项数、配置份数），CI 与本地都跑 |
| `sw_wobble.step`（不入库） | 真实 SW2019 装配：**20418** 三角形 / 203.20×305.94×198.95mm / 零警告 |
| `um_1159.step`（不入库） | 真实 SW2015 单件（Ultimaker 2+ 的 1159-D）：**256290** 三角形 / 42.3×214.8×320mm / 体积 **95865**mm³ / 零警告 |
| `step_bspline.step` | B 样条曲面夹具：同一方片写成 SolidWorks 简单实体与 AP214 复杂实体（含权重），CI 也跑 |
| `.github/workflows/ci.yml` | UCRT64 构建 + 自检 + no-ImGui 构建 + 文档校验，已在 Actions 双绿 |
| `gui_capture.py` | GUI 实拍脚本（按键 / 拖放 / 另存为模拟 + PNG 截图），18 个场景 |
| `full_check.py` | 全功能 + 资源占用检测脚本，产出 `test_reports/<时间戳>/report.md`；目录已 `.gitignore` |
| `demo_model.ply/.off/.glb/.gltf` | 同一模型的四种新格式演示文件 |
| `config.ini` / `config_*.ini` | 默认配置 + 示例（含 `config_round_cutout/slot.ini`、`config_colors.ini`） |
| `README.md` | 快速开始、操作、配置、颜色渲染、实现要点、已知限制 |
| `TUTORIAL.md` | 五种形状参数详解、笔记本面、颜色、工作流、FAQ |
| `test_model.obj` | 低模钻石，拖放验证用 |
| `test_color_model.obj` / `.mtl` | MTL 材质色演示（上半红 / 下半青） |
| `test_vertex_color.obj` | OBJ 顶点色演示（渐变钻石） |
| `preview_color.png` | 颜色渲染预览（MTL 彩色钻石） |
| `build_mingw.sh` / `run.sh` | 构建 / 运行脚本 |
| `PROJECT_STATUS.md` | 本文件（完整状态与踩坑） |
| `HANDOVER.md` | `main` 分支的接手入口摘要（新会话先读本文） |
| `release/` / `test_reports/` | 本地发布包 / 检测报告，均已 `.gitignore`，不入库 |
