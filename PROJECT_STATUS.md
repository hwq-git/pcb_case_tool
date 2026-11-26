# PCB Case Tool — 项目状态与交接

> **用途**：供下一个会话快速恢复上下文，避免重复踩坑、避免推翻已定决策。
> **更新时间**：2026-11-26 14:30
> **Git HEAD**：`5907278`（6 次提交，工作区干净）
> **项目路径**：`C:/Users/Administrator/WorkBuddy/spaces/2026_11_19_08-27-44/pcb_case_tool`
> **规模**：核心代码 1314 行 C++11、8 份配置、README 121 行、TUTORIAL 192 行、4 张预览图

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
- **引入 ImGui**：UCRT64 未安装，决定用「配置文件 + 快捷键」代替，保持零外部 UI 依赖。

**已定且验证过的技术决策**：

| 决策 | 原因 |
|---|---|
| C++11 + CMake + MinGW UCRT64 | 复用黑洞项目已验证的 `Vec3`/`Mat4` 与轨道相机，起点不是零 |
| OpenGL 3.3 Core / GLSL 330，单方向光 Blinn-Phong | 由 Mesa llvmpipe 软件渲染提供；HD3000 硬件只到 OpenGL 3.1 |
| 分段墙算法而非 CSG | 侧壁开孔按边界切成矩形段生成盒子，稳定、零外部几何库依赖 |
| 配置文件热重载（F5）而非 GUI 参数面板 | 用户是程序员，改 ini 比做 UI 更快 |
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
```

**三个硬性注意**：

1. **必须走 `run.sh`**：它设置 `GALLIUM_DRIVER=llvmpipe` 并准备 Mesa DLL。直接双击 exe 会走 ZINK/Vulkan 后端，报窗口创建失败 / 黑屏。
2. **编译前先关掉正在运行的 `pcb_case.exe`**：exe 被占用时复制失败（已修成不静默吞错），否则会一直运行旧版本。排查手法是对比 `main.cpp` / `pcb_case.exe` / `build/pcb_case.exe` 三者时间戳。
3. **`build_mingw.sh` 开头会 `rm -rf build`**：临时测试脚本别放 `build/`，放项目根目录或 `/tmp`。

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

---

## 4. 未完成 / 已知限制

### 4.1 提过但尚未实现（按用户可感知程度排序）

| 项 | 现状 | 备注 |
|---|---|---|
| **窗口内状态栏 / 文字提示** | `gStatus` 只 `printf` 到控制台，程序无任何文字渲染能力 | 用户不开控制台就看不到加载结果和报错；这是当前最影响体验的缺口 |
| **顶盖 / 底盒分件导出** | 只能整体导出一个 STL | 我曾主动提议（方便打印后组装），用户未回应 |
| **圆形 / 异形开孔** | `cutout` 和 `slot` 都只支持矩形 | 我曾主动提议；需要真正的 CSG 或轮廓布尔 |
| **导入模型的导出 / 另存** | `S` 固定导出 `gCaseMesh` 到 `case_output.stl` | 导入的 STL/OBJ 不能导出，也不能改文件名 |
| **OBJ 导出** | 无 | 只有 STL 导出 |
| **多文件拖放** | `dropCB` 只处理 `paths[0]` | 拖入多个文件时只开第一个 |
| **GUI 参数编辑** | 无，只能改 ini 再按 F5 | 早期主动决定，不算 bug |

### 4.2 明确的技术边界（写进 README，改动需谨慎）

- 开孔必须完全位于墙面范围内（超界自动裁剪）；分段墙会产生少量**内部重叠面**，切片软件一般自动处理，介意则需 Meshmixer / Netfabb 修复
- `keycap` 是四棱台近似，**无圆角、无碗形顶面**
- 安装柱只能是固定圆柱 / 圆环柱，不支持异形
- 查看器**不编辑导入的网格**：无选择、无变换、无网格修复、无测量
- 渲染只有单色 Blinn-Phong，**无材质 / 纹理 / MTL / 顶点色**；导入模型的颜色信息全部丢弃
- 简化阈值硬编码 `MAX_TRIS = 40000`（`main.cpp`）；简化结果**仅用于显示，不写回原文件**
- 软件渲染，百万三角形级仍会慢；PCB 场景（几百到几千面）流畅

### 4.3 工程债

- **无持久化测试套件**：所有自检程序（绕序检查、配置检查、拖放模拟、截图脚本）都是临时文件，验证完即删。改代码后没有一键回归测试。
- 无 CI、无单元测试框架
- `main.cpp` 397 行单体，渲染/交互/加载/导出混在一起，未分层
- 预览图是手工截图的 PNG 快照，不会随代码自动更新
- 文档与代码同步靠人工，README 的「已知限制」需随功能更新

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

---

## 7. 可复用的验证手法

- **无头自检**：临时 cpp 直接 `#include "mesh.h"`，链接 `mesh.cpp case_builder.cpp`，检查三角形数、包围盒、绕序、STL 导出回读。放项目根目录，别放 `build/`。
- **绕序检查**：`dot(normalize(cross(b-a,c-a)), normalize(n)) < -0.1` 计数，必须为 0。
- **GUI 实拍**：Python + `ctypes` 枚举窗口 → GDI `BitBlt` / `GetDIBits` → 纯 Python zlib 写 PNG（无 PIL）。用 `subprocess` 启动 exe 时要用**项目根目录的绝对路径**（DLL 都在那里）。
- **拖放模拟**：`PostMessageW(WM_DROPFILES=0x0233)` + `GlobalAlloc/GlobalLock`；ctypes 必须显式设 `restype/argtypes` 为 `c_void_p`，否则 64 位句柄被截断。

---

## 8. 下一个会话的建议起点

1. **优先补窗口内状态显示**：把 `gStatus` 画到窗口里（哪怕是简单的位图字体），用户不必开控制台就能看到「已加载 xxx（N 三角形）」和报错。这是当前最明显的体验缺口。
2. **分件导出 STL**：顶盖 / 底盒分别导出，方便打印后组装；改动集中在 `exportSTL()` 与 `buildCase()` 的分层生成。
3. **沉淀回归测试**：把反复手写的绕序检查 / 配置检查 / STL 回读做成一个 `selftest.cpp` 纳入仓库，避免每次改几何都临时造脚本。

**不要做的事**：不要把项目拉回「动画软件 / 编辑器」方向；不要为了「纯 C」推翻现有 C++11 代码；不要引入 ImGui；不要为圆形开孔贸然引入 CSG 库（会破坏当前零外部几何依赖的优势）。

---

## 9. 文件索引

| 文件 | 作用 |
|---|---|
| `main.cpp` | 渲染循环、轨道相机、交互快捷键、拖放、加载/导出入口 |
| `mesh.h/cpp` | 网格结构、几何图元、STL/OBJ 读写、UTF-8 路径打开、顶点聚类简化 |
| `case_builder.h/cpp` | 配置解析、外壳与 5 种形状生成 |
| `math3d.h` | `Vec3` / `Mat4`（复用自 `blackhole_simulation`） |
| `config.ini` | 默认矩形 PCB 外壳配置 |
| `config_*.ini` | 球体 / 椭球 / 键帽 / 笔记本 A/B/C/D 面示例 |
| `README.md` | 快速开始、操作、配置、实现要点、已知限制 |
| `TUTORIAL.md` | 五种形状参数详解、笔记本面、工作流、FAQ |
| `test_model.obj` | 低模钻石，拖放验证用 |
| `build_mingw.sh` / `run.sh` | 构建 / 运行脚本 |
| `PROJECT_STATUS.md` | 本文件 |
