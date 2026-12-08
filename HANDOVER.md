# PCB Case Tool — 接手文档

> **用途**：新分支 / 新会话的接手入口。读完本文再动手；完整历史、踩坑与文件索引见 [`PROJECT_STATUS.md`](PROJECT_STATUS.md)，逐次变更见 [`CHANGELOG.md`](CHANGELOG.md)。
> **分支**：`main`，HEAD 见 `git log -1`（每批改动后都推送 origin/main）。
> **最新发布**：2026-12-08，Release `v1.0.3`（硬件加速版 + 软件渲染版，244 项自检）。`3ceeb8c` 之后的改动已全部进 Release。
> **更新时间**：2026-12-03（B 样条曲面补全批次，**244 项自检**）。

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

- **3D 查看**：STL / OBJ / PLY / OFF / glTF 2.0 / GLB / USDZ / USDA / USD 读写（`.usd` 限文本层，二进制 crate 明确报错）；FBX 7.x / DAE / STEP(STP) / VDB 只读。共 **14 个读取扩展名（12 类格式）、9 个导出格式**。
- **glTF/GLB**：`byteStride` / `normalized` / `sparse` accessor，`TRIANGLES` / `TRIANGLE_STRIP` / `TRIANGLE_FAN`，基础色贴图，CPU 蒙皮静止姿态（不播动画）。
- **STEP B-rep**：AP203/214 实用子集——PLANE / 圆柱 / 圆锥 / 球面 / 环面 / **B 样条曲面（含有理权重）**，带孔端面三角化，圆柱孔壁按面网格生成。**B 样条有两种写法都要认**：SolidWorks 写简单实体 `B_SPLINE_SURFACE_WITH_KNOTS`（度数 + 控制点 + 节点共 13 个参数），AP214/Ultimaker 写复杂实体（度数在 `B_SPLINE_SURFACE`、节点在 `_WITH_KNOTS`、权重在 `RATIONAL_B_SPLINE_SURFACE`）；求值走 NURBS Book A2.2/A2.3，反投影是阻尼高斯-牛顿 + 回溯线搜索，**遇到秩 1 的退化窄带（u/v 方向近乎平行，反投影有无穷多解）改走三维兜底三角化**。**边曲线有两条路径**：优先 PCURVE；文件里没有 PCURVE 时（SolidWorks 全部如此）直接采样三维 `LINE/CIRCLE/B_SPLINE_CURVE_WITH_KNOTS` 再反投影到参数域。**单位**：读全局 `SI_UNIT` 前缀与 `INCH/FOOT/MIL` 并换算 mm（匹配已容忍空格，且英制优先于 `SI_UNIT($,.METRE.)`）。**装配**：`ITEM_DEFINED_TRANSFORMATION` + NAUO 判定父子，`P1·P2⁻¹` 直接是「子→父」，**不要整体取逆**；同一零件被多次引用时按实例展开（6 个铆钉各出一份）；`SHAPE_REPRESENTATION ↔ ADVANCED_BREP_SHAPE_REPRESENTATION` 的别名关系会把变换传播到真正带面的 rep。仍不认 `BEZIER_SURFACE` 等，会计数并经 `lastLoadWarning()` 在状态栏 + HUD 黄字说明；`MAPPED_ITEM` 同样只提示。
- **FBX / DAE / USD 元数据**：读取 FBX `GlobalSettings.UnitScaleFactor` / `UpAxis`、DAE `<unit meter>` / `<up_axis>`、USD `metersPerUnit` / `upAxis`，统一施加缩放与 Z/X-up→Y-up 转换；无元数据的旧文件保持原行为。**FBX 新增**：沿父链累乘 `Lcl` 变换（带环保护），嵌套层级不再错位。
- **贴图**：OBJ+MTL `map_Kd`、glTF 基础色贴图（vendored stb_image）、独立图片与模型一起打开；V 方向按格式区分：glTF 不翻转，OBJ/Blender 翻转。
- **参数化外壳**：`config.ini` 控制板尺寸、安装孔、矩形/圆/椭圆/多边形开孔；5 种形状预设；底盒与顶盖分件导出。
  - **安装孔径逐孔生效**：`hole = x, z, 孔径` 的第三个参数现在真的控制柱内半径（旧版被忽略，恒用 `post_hole_r`）；缺省才回退全局值。
  - **顶盖新增定位唇边**（0.8×1.2 mm），分件导出时顶盖自动平移到打印床（minY→0），不再悬在 `wall_top` 高度。
- **连接器开口库**（新增）：8 种标准面板开口 `usb_c / usb_a / micro_usb / mini_usb / hdmi / rj45 / dc5521 / db9`，按标准尺寸 + `connector_tol` 余量生成圆角矩形（`dc5521` 为圆形）；型号未知或开口超出墙面直接报错。
- **颜色渲染**：OBJ 顶点色、MTL `Kd`、PLY/COFF 颜色、glTF `COLOR_0`/`baseColorFactor`；ini 配色 F5 生效；**C** 切换自带色与统一色。
- **ImGui 面板（可选）**：按 **I** 开关，编辑 shape/尺寸/颜色并「应用并重建」，「从 ini 重载」；不写回 ini。
- **3D 打印切片**：**L** 沿 Y 轴切片并叠加层轮廓预览，`,` / `.` 翻层，**F6** 重切；**P** G-code，**Shift+P** SVG，**Ctrl+Shift+P** DXF；切片用未简化原始网格。
  - 孔环外壳按嵌套深度奇偶向**实体侧**偏移（旧版内环被缩进空腔，孔边没墙）。
  - 偏移做了自交检测：尖角/窄槽自交时逐步减小偏移量，仍自交则退回原轮廓（宁可少一圈，不画刺状线）。
- **交互**：左键转 / 右键平移 / 滚轮缩放；`F5` 重建、`O` 打开、`[ ]` 切换、`A` 全部、`S/E` 导出、`Shift+S/E` 分件、`Ctrl+S` 另存为、`C` 颜色、`W/B/K/G/R/H`、`I` ImGui、`L/F6/,/.` 切片、`P` 导出、`H` 帮助。
- **USD 导出**：`.usda` / `.usd` / `.usdz`；USDZ 为合规 Store ZIP、USDA 第一条目、数据 64 字节对齐；写出 UV 为 `primvars:st`。
- **导入模型坐标**：默认 XZ 居中、底面贴地、多件并排（便于查看）；`export_original_coords = 1` 可保留文件原始坐标，导出回 CAD 才严格对得上（只影响此后加载的模型）。
- **网格处理**：保边界顶点聚类简化（不拉平安装孔）、角度加权重算法线 `computeNormalsAngleWeighted`、显式补洞 `fillMeshHoles`（默认不调用）。**注意**：后两者仍是**无头 API**，界面没有入口。
- **CLI**：`pcb_case --formats` 输出真实读取/写出/过滤器清单（供文档校验与排障）。
- **检测脚本**：`full_check.py` 跑全部自检 + 18 个 GUI 场景 + CPU/RSS/提交内存/句柄采样，产出 `test_reports/<时间戳>/report.md`；`tools/check_docs.py` 校验文档与代码是否一致（格式数、界面文案、自检项数、配置份数）。
- **HUD**：stb_truetype（vendored）跨平台画中文到纹理 + 屏幕空间 quad；顶部信息条、底部消息历史。

---

## 3. Git / Release 状态

- 远端：`origin https://github.com/hwq-git/pcb_case_tool.git`；`main` 已同步（2026-12-03 批次推送）。
- **CI 已在真实 runner 跑通**：GitHub Actions（`windows-latest` + UCRT64）构建、`selftest`、`-DPCB_ENABLE_IMGUI=OFF` 构建与自检全部通过。文档校验步骤最初失败的原因不是校验不通过，而是**终端默认 cp1252 编码打印中文时抛 `UnicodeEncodeError`**；已在脚本内 `reconfigure(encoding='utf-8')` 修复。以后再挂先排查环境/编码，不要先怀疑文档。
- 最新 Release：**v1.0.3** — https://github.com/hwq-git/pcb_case_tool/releases/tag/v1.0.3（GPU 2.5 MB / Software 55.5 MB）。含 `def3ed5` 之后的全部改动（连接器库、STEP 装配变换、真实 SW 装配体验证、B 样条曲面补全等）。
- 历史 Release：**v1.0.1**（仅依赖补全）、**v1.0.0**（首个双包）。
  - `pcb_case_tool_gpu_v1.0.0.zip`：不附带 Mesa `opengl32.dll`，用系统 OpenGL 3.3 Core。
  - `pcb_case_tool_software_v1.0.0.zip`：附带 Mesa `opengl32.dll`，强制 `GALLIUM_DRIVER=llvmpipe`，适合无独显 / 远程桌面 / 老核显。
  - 两个包均含 `pcb_case.exe`、`glew32.dll`、`glfw3.dll`、`zlib1.dll`、`config.ini`、示例模型、`run.sh`、Windows 批处理与 `README.txt`。
- 本机无 `gh` CLI；Release 通过 GitHub REST API + Git Credential Manager 创建。
- **发布已自动化**：`python tools/release.py v1.0.4`（或加 `--dry-run` 只打包）自动完成编译 → objdump 递归扫依赖闭包 → 生成 GPU/Software 两目录 + README.txt → 打 zip → 创建 Release 并上传。依赖闭包会自动区分 MSYS2 DLL（打包）与系统 DLL（跳过），**不再手工复制 DLL**。
- **推送坑**：默认 `git push` 走 schannel 会 TLS 握手失败；实测可用 `git -c http.version=HTTP/1.1 -c http.sslBackend=openssl push <带 token 的 URL> main`。推送后用 GitHub API 核验远端 SHA。
- **CI**：`.github/workflows/ci.yml` 已写（UCRT64 构建 + 自检 + `-DPCB_ENABLE_IMGUI=OFF` 构建 + `tools/check_docs.py`），但**本机没有 runner，尚未在真实 GitHub Actions 上跑过**。首次 push 后要盯一次日志，很可能需要调 MSYS2 action 的包列表/缓存键。
- `release/` 为本地打包目录，已 `.gitignore`；源码改动需提交并推送后再打新 Release。

---

## 4. 环境与一键复现

- 硬件：i3-2370M / 8GB / HD3000（硬件仅 OpenGL 3.1，靠 Mesa llvmpipe 提供 GL 3.3 Core）。
- 工具链：MSYS2 UCRT64 `/c/msys64/ucrt64`，GCC 16.2、CMake 4.5、Python 3.13；依赖 glfw3 / GLEW / OpenGL / zlib；ImGui、stb_image 为 vendored 源码。
- 中文字体：`C:/Windows/Fonts/simhei.ttf`，缺失时退回内置英文字形。

```bash
cd pcb_case_tool
./build_mingw.sh                   # 编译 + 全量自检（当前 244 项）+ 复制 exe
./run.sh                           # 软件渲染启动（llvmpipe），必须走脚本
./run.sh config_colors.ini         # 彩色外壳演示
./run.sh demo_connector.ini        # 连接器开口演示（前面板 USB-C）
./run.sh demo_model.ply demo_model.glb
./build/pcb_case.exe --formats     # 打印真实格式表（文档校验数据源）
python gui_capture.py gui_shots_check default slice step_front
python tools/check_docs.py         # 文档一致性校验，17 项
python tools/fetch_real_samples.py # 下载真实 SolidWorks 装配体（可选，自检据此跑 5 条真实文件断言）
python full_check.py               # 全功能 + 资源占用检测，产出 test_reports/<时间戳>/report.md
```

**六个硬性注意**：

1. **必须 `./run.sh` 启动**：直接双击 exe 可能走错误 OpenGL 后端而黑屏。硬件加速机器用 GPU 包里的 `run_gpu.bat` / 去掉 `GALLIUM_DRIVER` 的脚本。
2. **编译前关掉正在运行的 `pcb_case.exe`**：exe 被占用时复制失败，会一直跑旧版本。
3. `build_mingw.sh` 开头 `rm -rf build`：临时脚本放项目根目录，别放 build/。
4. 构建脚本在复制 exe 前跑 `selftest.exe`，失败即中断、exe 不更新——这是设计不是故障。**项数以输出为准，不要在文档里写死**（历史教训：文档写 178 / 206 / 230 / 235，代码早已 244）。
5. ImGui 后端**不能调用 `glfwSet*Callback`**（本机 `glfw3.dll` 会段错误）；事件从 `main.cpp` 回调显式转发给 `UiPanel::onKey/onChar/onMouse/onCursor/onScroll`。`UiPanel::init` 传 `GLFWwindow*`，不是 HWND。
6. 改完文档/格式相关代码，**跑一次 `tools/check_docs.py`**：它会用 `--formats` 的真实输出反向校验 README/TUTORIAL/界面文案，防止数字再次漂移。

---

## 5. 验证状态（2026-12-03）

- `./build_mingw.sh`：**244 / 244**（其中 10 项是真实 CAD 文件断言，需先跑 `tools/fetch_real_samples.py`，否则打印「[跳过]」）；`-DPCB_ENABLE_IMGUI=OFF` 降级构建同样全绿；两者在 GitHub Actions 上均通过。
- `python tools/check_docs.py`：**17 项通过**（14 读 / 9 写 / 8 过滤器 / 11 份配置 / 界面文案含 usda / 无过期数字）。
- 本轮新增断言（均已通过）：
  - 文本 `.usd` 经 `loadMeshAuto` 正常加载；二进制 crate 被拒绝且 err 含 `crate`。
  - `hole` 第三参数实测柱内半径 **1.6**（旧代码恒为 1.0）；孔径 0.25 与缺省回退 1.0 各一条。
  - 另存为过滤器与后缀表同为 8 项，末两项为 USDA / USDZ。
  - STEP 丢面计数可见、完整 STEP 零误报；英制夹具按 **25.4** 放大。
  - FBX 父 +10、子 +5 → **x=15**（修复了反序兼容造成的父子环，旧逻辑会累乘成 240）。
  - 圆管切片外环壳 **9.8** / 内环壳 **5.2**（旧版内环 4.8）。
  - 顶盖唇边高度与 4 段几何；分件导出顶盖 minY≈0。
  - `connector` 各型号开口尺寸、越界报错、未知型号报错。
  - `export_original_coords=1` 不居中/不贴地/不并排。
- STEP 装配专项：`ext_assembly.step`（完整 CDSR/NAUO 链）子件平移到 **x=10..11**；`ext_assembly_plain.step`（无 NAUO）同样定位但 HUD 提示「方向按默认顺序推断」；`ext_assembly_rev.step`（rep_1=装配体）不取逆后仍在 **x=10..11**。
- **B 样条夹具**：`step_bspline.step` —— 同一块 10×10 方片分别写成 SolidWorks 简单实体与 AP214 复杂实体（含 `RATIONAL_B_SPLINE_SURFACE` 权重）。断言：两种写法都解析成功、无丢面警告、包围盒 30×10mm、共 4 个三角形。这条保证 CI（拿不到真实文件）也能覆盖 B 样条解析路径。
- **真实 CAD 文件专项（最重要）**：两个样本都由 `tools/fetch_real_samples.py` 下载，**不入库**（体积 + 第三方版权），自检检测不到就打印「[跳过]」。
  - `sw_wobble.step` = SolidWorks 2019 装配体（英寸、全程无 PCURVE、6 个铆钉实例、13 张 B 样条圆角面）。断言：能打开、X 跨度 **203.20mm**（8 英寸）、总高 **305.9mm**（未应用装配变换时是 362mm）、三角形 > 15000、**B 样条面导入后无丢面警告**。
  - `um_1159.step` = Ultimaker 2+ 的 1159-D（SolidWorks 2015、毫米、AP214 复杂实体 B 样条）。断言：能打开、无丢面警告、总高 **320mm**、三角形 > 25 万、**有符号体积 ≈ 95865mm³**（缺 12 张肋面时是 90484，差 5380 ≈ 12 条 0.5×285mm 肋）。体积是这里最硬的判据：面错位或翻转会立刻把数字打离谱。
- 真实文件交叉核对（人工，一次性）：10 个 `ITEM_DEFINED_TRANSFORMATION` 的平移与文件里装配 rep 的 11 个 `AXIS2_PLACEMENT_3D` 原点**逐个相等（10/10）**——这是判定变换方向没搞反的依据，比任何手写夹具都硬。
- 真实装配体 GUI 实拍（人工）：`gui_shots_real/shot_real_front.png` / `shot_real_top.png` / `shot_real_back.png`——碗形底座 + 中央管 + 盘内 6 条肋连续闭合，无整块缺失；HUD 显示 `20418 三角形`（B 样条面补全前是 19907，且带「13 个面未导入」黄字；现在无警告）。**拍大模型要设 `PCB_CAPTURE_WAIT`**：2 万面给 7 秒，25 万面（`um_1159`）要 120 秒——GUI 里还会跑显示简化（256290→17559），比无头路径慢一个数量级；等不够只会拍到空白窗口（默认 2 秒时 llvmpipe 连首帧都没画完）。装配结构：4 个独立零件 + 6 个 `Push In Rivet` 实例（NAUO5~10 同指 child PD `#36`，各有独立 CDSR），其中铆钉体积小、在当前缩放下肉眼难辨，靠上面的数值核对而非视觉。
- STEP 专项：`step_brep_m3.step` 加载 21 个面，包围盒约 6.35 × 5.5 × 2.4 mm，体积约 46 mm³，孔壁三角形 980 个。
- GUI 实拍：`gui_shots_assembly/shot_default.png`（本轮重建后 704 三角形，盒体/顶盖/柱完整）；`gui_shots_fix1/`（`shot_default.png` / `shot_slice.png` / `shot_connector.png` / `shot_connector_front.png`）；历史实拍见 `gui_shots_step/`、`gui_shots_ext/`、`gui_shots_texture*/`、`gui_shots_skin/`、`gui_shots_slice/`、`gui_shots_usd/`。
- `um_1159` GUI 实拍（人工）：`gui_shots_bspline/shot_step_front.png` —— 细长管件 + 端部块体连续闭合，无破洞或外翻尖刺；`gui_shots_bspline/shot_wobble.png` 是同一轮重拍的装配体。
- 综合检测：`full_check.py` 上一轮结果见 `test_reports/20261202_154342/report.md`（当时 206 项）；本轮改动后**建议重跑一次**。
- 参考实现：IfcOpenShell 的 C++ `ifcparse` + OpenCascade `BRepMesh`（按面独立网格化）；tinygltf（accessor/拓扑）；assimp（FBX/DAE/USD 单位与上轴）。本项目未引入 OCCT。

---

## 6. 已知限制与工程债（诚实清单）

**几何 / 外壳**
- 开孔轮廓按竖直线截面取外包区间，**只适合凸或星形简单多边形**；凹轮廓的凹陷会被填平。圆/椭圆孔是正多边形近似，不引入 CSG。
- 安装柱只到「PCB 板上方 2 mm」，是**定位柱而非螺丝柱**；顶盖靠唇边定位，**没有螺丝孔 / 卡扣 / 沉头**，不能锁死。
- 顶盖是一整块平板 + 唇边，无圆角、无倒角、无壁厚抽壳；`keycap` 无圆角/碗形顶面。
- 分段墙在相邻段之间仍有少量共面/内部重叠面，介意就用 Meshmixer / Netfabb 修复。

**切片**
- offset 是「自交检测 + 回退」，**不是 Clipper 级布尔化**；极端尖角仍可能少一圈壳。
- 轮廓缝合依赖截面线段端点精确重合，自相交/非流形网格会得到错误轮廓。
- 无回抽 / 多材料 / 支撑 / 速度分层 / 桥接；填充为单向光栅；无 3MF 导出、无打印时间/耗材估算。G-code 是几何骨架，生产前请在专业切片软件核对。

**格式**
- STEP：曲面覆盖 PLANE / 圆柱 / 圆锥 / 球面 / 环面 / **B 样条（含 NURBS 权重）**；`BEZIER_SURFACE` 等仍不读，会明确提示丢面数。B 样条的三角化有两种路径：参数域耳切（环正常时）与三维兜底（反投影退化时），**兜底路径不做面内细分**，大块曲面会有可见棱面；参数域网格细分还没做。装配只处理 `ITEM_DEFINED_TRANSFORMATION`，`CARTESIAN_TRANSFORMATION_OPERATOR_3D` 等其它算子记为未解析并提示；`MAPPED_ITEM` 不展开；rep 图有环时按深度 + 实例上限截断。**方向假设**：`ITEM_DEFINED_TRANSFORMATION` 的 item1 是父坐标系里的放置、item2 是零件基准（SolidWorks 实测 10/10 成立），其它导出器若相反会整体错位——目前无自动判别。
- 真实文件覆盖度：只在 **SolidWorks 2019/2025** 与 EUCLID(1998) 上验过；CATIA / NX / Creo / FreeCAD 的导出尚未实测。
- FBX：不支持 6.x / 骨骼动画 / NURBS；只累乘 `Lcl`（不处理 `PreRotation` / `PostRotation` 的全组合）。
- DAE：不读完整材质与控制器（蒙皮权重不参与）。
- USDZ / USDA / USD：只认 USDA 文本层，USDC 二进制 crate 明确报错。
- VDB：是体素立方体表面而非等值面；导出未实现（需完整 OpenVDB tree/level-set 编码，见 PROJECT_STATUS 3.21）。
- 格式回归夹具偏小：`ext_demo.*` 多为 1–2 个三角形，VDB 只有 4 个体素；**能证明 dispatch 正确，不能证明能开真实 DCC/CAD 文件**。`ext_inch.step` / `ext_nested.fbx` 是本轮补的单位与层级夹具。
- DXF 只写 `ENTITIES` 段，无 `LAYER` 表。

**渲染 / 平台**
- 单方向光 Blinn-Phong；不支持法线贴图 / 粗糙度 / 自发光 / 完整 MTL。
- 查看器**不编辑导入网格**：无选择、无变换、无测量、无模型树、无剖切。
- HUD 文字用 **stb_truetype**（vendored）跨平台渲染，文件对话框用 **tinyfiledialogs**（vendored），**不再依赖 Windows GDI / comdlg32**；Linux 编译由 GitHub Actions（ubuntu-latest）持续验证。中文字体按平台探测（`font_io.cpp` 的 `findSystemCJKFont()`），缺字体时退回英文。
- `fillMeshHoles` / `computeNormalsAngleWeighted` 无界面入口。

**工程**
- CI 已写但**未在真实 runner 验证**。
- 文档与代码的强一致靠 `tools/check_docs.py` 兜底，但它只覆盖格式数/界面文案/自检项数/配置份数，**语义描述仍需人工审**。

---

## 7. 下一步建议（按性价比）

1. **先 push `def3ed5` 并盯一次 CI**：这是唯一能证明 CI 文件可用的方式；失败大概率在 MSYS2 包列表/缓存键。
2. **更多导出器样本**：CATIA / NX / Creo / FreeCAD 各导一个多体装配，验证 item1/item2 方向假设与 `MAPPED_ITEM`；有样本后再决定是否加自动方向判别。
3. **B 样条的网格质量**：现在能完整导入，但退化窄带走三维兜底（无面内细分），大块 B 样条曲面会显棱面。下一步是参数域自适应网格（按曲率/弦高细分），而不是继续加曲面类型。
4. **外壳走向可制造**：螺丝柱贯穿到顶盖 + 顶盖沉头孔、壁厚抽壳、圆角/倒角、卡扣。当前是「示意壳」，不是「能锁的零件」。
5. **真实格式夹具集**：把 `tools/fetch_real_samples.py` 扩到每个格式 3 个样本（混合单位、装配、多材质、凹轮廓），把「支持」从 dispatch 级提升到文件级。
6. **切片器升级**：层间交替角度、轮廓/填充搭接、回抽与首层附加实心、3MF 导出、时间/耗材估算；offset 若要彻底正确再考虑 vendored Clipper2（会打破零几何依赖，需评估）。
7. **「PCB 到手即壳」闭环**：导入 KiCad/Altium 板 STEP 或板轮廓 DXF + 元件高度表 → 自动生成开孔与柱位。这是相对 Blender/FreeCAD 的真正差异化。
8. **UI 细化**：ImGui 面板加「保存参数到新 ini」；HUD 文字已从 GDI 迁到 stb_truetype、文件对话框已换 tinyfiledialogs（跨平台已就绪），下一步可考虑把 HUD 也迁到 ImGui 统一渲染。
9. **发布自动化**：已脚本化（`tools/release.py`）；下一步补 Linux 打包（AppImage / tar.gz）与 macOS 打包。

**接手前必读**：`PROJECT_STATUS.md` 第 1 节（不要重启的方向）与第 5 节（踩过的坑）；几何改动后必须跑 `selftest` 的绕序与孔壁检查；改格式数量/界面文案后必须跑 `tools/check_docs.py`。

---

## 8. 关键文件

| 文件 | 作用 |
|---|---|
| `main.cpp` | 渲染循环、轨道相机、快捷键、事件转发、`--formats` |
| `mesh_io.h/cpp` | 14 扩展名 / 12 类格式读取、9 种写出统一分派、`lastLoadWarning()`、文件对话框过滤器 |
| `mesh_formats.h` / `ply_off_io.cpp` / `gltf_io.cpp` | PLY / OFF / glTF-GLB 读写；glTF sparse/拓扑/贴图/蒙皮 |
| `ext_formats.h` / `ext_common.cpp` / `fbx_io.cpp` / `dae_io.cpp` / `step_io.cpp` / `usdz_io.cpp` / `vdb_io.cpp` | 五种扩展格式（USD 可读写）+ 公共底座（zlib/ZIP/CRC32/XML/耳切） |
| `ext_demo.*` / `ext_inch.step` / `ext_nested.fbx` / `ext_assembly*.step` / `step_brep_m3.step` | 格式回归夹具（单位、FBX 层级、STEP 装配父子与反转、B-rep 螺母） |
| `model_manager.h/cpp` | 模型列表、简化/原始网格、并排、切换、导出收集、`exportOriginalCoords` |
| `ui_panel.h/cpp` / `third_party/imgui/` | 可选 ImGui 面板（关闭时 no-op）+ vendored v1.90.9 |
| `mesh.h/cpp` / `texture_io.*` / `third_party/stb/` | 网格结构、几何图元、保边界简化 / 角度法线 / 补洞、图片解码与贴图 |
| `case_builder.h/cpp` | 配置解析、轮廓开孔、5 种形状、分件生成、逐孔孔径、唇边 |
| `connectors.h/cpp` | 8 种连接器面板开口库（尺寸 + 余量 + 校验） |
| `hud.h/cpp` / `file_dialog.h/cpp` | 跨平台文字 HUD（stb_truetype）/ 跨平台文件对话框（tinyfiledialogs） |
| `font_io.h/cpp` | 字体加载与文字光栅化（stb_truetype），跨平台中文字体探测 |
| `slicer.h/cpp` | 切片引擎、轮廓缝合/孔环偏移/自交回退、G-code/SVG/DXF |
| `selftest.cpp` / `gui_capture.py` / `full_check.py` | 244 项无头自检 / 18 场景 GUI 实拍 / 全功能与资源检测报告 |
| `tools/check_docs.py` | 文档与代码一致性校验（格式数、文案、项数、配置份数） |
| `tools/fetch_real_samples.py` | 下载真实 CAD 样本到项目根（`sw_wobble.step` 等，已 `.gitignore`；含体积/结构校验与来源说明） |
| `step_bspline.step` | B 样条曲面夹具：简单实体 + AP214 复杂实体（含权重）两种写法，CI 也跑 |
| `sw_wobble.step`（根目录，不入库） | 真实 SolidWorks 2019 装配体；`--info` 实测 20418 三角形 / 203.20×305.94×198.95mm / 零警告 |
| `um_1159.step`（根目录，不入库） | 真实 SolidWorks 2015 单件（1159-D）；`--info` 实测 256290 三角形 / 42.3×214.8×320mm / 体积 95865mm³ / 零警告 |
| `.github/workflows/ci.yml` | UCRT64 构建 + 自检 + no-ImGui 构建 + 文档校验（已在 GitHub Actions 跑通，`1ee0635` 双绿） |
| `config*.ini` / `demo_connector.ini` / `demo_model.*` / `test_texture.*` | 默认与示例配置（共 11 份）、演示模型与贴图资源 |
| `release/` / `test_reports/` | 本地发布包与检测报告目录，均已 `.gitignore`，不入库 |
| `PROJECT_STATUS.md` / `HANDOVER.md` / `CHANGELOG.md` | 详细状态与踩坑、本文、变更说明 |
