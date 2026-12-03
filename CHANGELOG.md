# 变更说明（2026-12-03）

> 变更按时间倒序记录（近三轮：B 样条曲面补全 → 真实 SolidWorks 装配体回灌验证 → STEP 装配变换 + CI 实跑；更早：宣称-实现对齐 → 五种只读格式 → OBJ 贴图修复 → 贴图颜色/UV → 贴图支持 → 蒙皮修复 → 3D 切片 → 可选 ImGui + 六格式）。
> **配套文档**：[`README.md`](README.md) 用法、[`TUTORIAL.md`](TUTORIAL.md) 教程、[`PROJECT_STATUS.md`](PROJECT_STATUS.md) 完整状态与全量踩坑表、[`HANDOVER.md`](HANDOVER.md) 接手入口

---

## 本轮：B 样条曲面补全（2026-12-03）

**背景**：上一轮真实文件回灌后，`um_1159.step` 与 `sw_wobble.step` 的剩余缺口**全部是 `B_SPLINE_SURFACE`**——SolidWorks 导出圆角、加强肋、管件的常用曲面。这是 STEP 里最后一块整类缺口。

**先纠正一个假象**：上一轮记的 `um_1159.step`「430 面未导入」是样本只下到约 7MB（HTTP 截断）造成的；完整 9.79MB 文件的真实缺口只有 **12 个 B 样条面**。样本残缺会伪装成解析缺陷，下完先核字节数。

| 类别 | 改动 |
|---|---|
| STEP 曲面 | 新增 `kind==5` B 样条曲面：**两种写法**都支持——SolidWorks 简单实体 `B_SPLINE_SURFACE_WITH_KNOTS`（13 参）与 AP214 复杂实体 `( BOUNDED_SURFACE() B_SPLINE_SURFACE(...) B_SPLINE_SURFACE_WITH_KNOTS(uM,vM,uK,vK,..) RATIONAL_B_SPLINE_SURFACE(w) )` |
| NURBS 求值 | 照 NURBS Book A2.2 / A2.3 实现 `basisFuns` / `basisDerivs`，有理形式走商法则；`bu==0 && bv==0` 的支集外控制点跳过 |
| 反投影 | 阻尼高斯-牛顿 + 回溯线搜索 + 粗网格换种子；**不夹边界**（夹了会把解钉在角点，残差 285mm 永不下降） |
| 退化兜底 | `um_1159` 末端肋面是 0.5mm×285mm 的**秩 1 退化窄带**，反投影无穷多解。按「uv 面积 / 真实面积 ∈ [0.75,1.5]」判退化，退化面走三维路径：`resolveLoopXYZEdges`（复用 `CurveCache` 保证与相邻面重合）→ Newell 平面 → 耳切 → 索引版 `bridgeHolesIdx` 接内环 |
| 客观判据 | `--info` 新增 `INFO_VOLUME`（散度定理）。开口边统计试过但无判别力（T 型接缝让完好的螺母也有上千条），已删 |
| 夹具 | 新增 `step_bspline.step`：同一 10×10 方片写成简单实体与带权重的复杂实体，沿 +X 平移 20，CI 也能覆盖两条解析路径 |
| 诊断 | `STEP_NO_BSPLINE=1` 可禁用 B 样条做 A/B 量化 |
| 验证 | 自检 **235 → 244**；`um_1159` 零警告 / 体积 95864.6mm³；`sw_wobble` 零警告 / 20418 三角形 |

**A/B 量化**：`STEP_NO_BSPLINE=1` 下 `um_1159` 体积 90484.22 → 95864.60（**+5380mm³** ≈ 12 条 0.5×285mm 肋）；`wobble` 仅 +365（毫米级圆角片）。数字对得上，说明补的是真几何而不是「三角形变多了」。

**实测对比**：

| 文件 | 之前 | 之后 |
|---|---|---|
| `um_1159.step` | 255624 三角形 / 12 面未导入 | **256290** / 零警告 / 42.3×214.8×**320**mm / **95864.6**mm³ |
| `sw_wobble.step` | 19907 三角形 / 13 面未导入 | **20418** / 零警告 / 203.20×305.94×198.95mm |
| `step_brep_m3.step` | 2623 / 47.40mm³ | 不变（回归无影响） |

GUI 实拍：`gui_shots_bspline/shot_step_front.png`（管件 + 端部块体连续闭合）、`shot_wobble.png`。**25 万面要 `PCB_CAPTURE_WAIT=120`**，GUI 还要跑显示简化 256290→17559。

---

## 本轮：真实 SolidWorks 装配体回灌验证（2026-12-03）

**背景**：上一轮的装配方向只用自写夹具验证，夹具与解析器出自同一套理解，无法自证。本轮改用真实导出文件回灌，一次暴露 5 个夹具测不出的缺陷。

| 类别 | 改动 |
|---|---|
| STEP 边曲线 | SolidWorks **完全不写 PCURVE**，新增 `CurveGeom3` / `parseCurveGeom3` / `evalBSpline3D` / `sampleCurve3D`：无 PCURVE 时直接采样三维 LINE / CIRCLE（含整圆）/ B 样条再反投影到参数域 |
| STEP 单位 | `stepUnitToMM()` 去全部空白后匹配、**英制优先于 SI**、SI 分支要求窗口内有 `LENGTH_UNIT`；修掉 `SI_UNIT ( $, .METRE. )` 带空格与毫米抢先返回两个 bug |
| STEP 实体扫描 | `subEntityArgs()` 改完整标识符边界匹配 + 容忍括号前空格，修掉 `REPRESENTATION_RELATIONSHIP (` 永不匹配、且新旧名互为前缀的误判 |
| STEP 装配 | 新增别名传播（沿无变换 SRR 把变换扩散到带面的 `ADVANCED_BREP_SHAPE_REPRESENTATION`）；支持简单实体形式的 `SHAPE_REPRESENTATION_RELATIONSHIP`；**删除 rep 顺序反转分支的二次 `rigidInverse`**（实际算成了 `P2·P1⁻¹`）；同一零件多实例逐个展开（BFS + 深度/实例上限） |
| STEP 曲面 | 新增 `SPHERICAL_SURFACE` / `TOROIDAL_SURFACE` 求值与反解；mesh 快捷路径放开到 kind 1/3/4。`sw_wobble.step` 缺面 71 → 13，三角形 9201 → 19907 |
| 错误提示 | 空网格分流：0 个 `ADVANCED_FACE` → 「只有装配结构」；有面但全失败 → 报数量与支持曲面列表 |
| CLI | 新增无头检查入口 `./pcb_case.exe --info <file>`，输出 `INFO_OK/TRIS/BBOX/SIZE/WARN/ERR` |
| 夹具修正 | `ext_assembly_rev.step` 的 IDT 方向原与真实文件相反，连带断言「反转时取逆」一起改为「不取逆，仍在 +10」 |
| 样本 | 新增 `tools/fetch_real_samples.py` 下载 `sw_wobble.step`（SW2019 / 英寸 / 6 铆钉实例）；样本不入库（体积 + 第三方版权），`.gitignore` 覆盖 |
| 验证 | 自检 **235 / 235**（新增 5 条真实文件专项，缺文件时「[跳过]」）；10 个装配变换与文件坐标原点 **10/10 数值相等**；8 英寸 = 203.20mm |

**真实样本实测**：`sw_wobble.step` 19907 三角形 / 203.20×305.94×198.95mm / 13 面（B 样条）未导入；`um_1159.step`（SW2015 单件）1540 三角形 / 430 面未导入；`linkrods.step`（EUCLID）4460 三角形 / 1 面；`screw.step`（EUCLID）零警告；`sw_fidget.step`（SW2025 仅结构）明确报「只有装配结构」。

---

## 本轮：STEP 装配变换 + CI 实跑（2026-12-03）

| 类别 | 改动 |
|---|---|
| STEP 装配 | 应用 `ITEM_DEFINED_TRANSFORMATION`（子→父 = P1·P2⁻¹）；按 CDSR→PDS→NAUO 判定父子，rep 顺序反转时取逆；多级按 rep 图累乘并带环保护。**注：本条的「反转时取逆」已被上一条真实文件验证推翻并删除** |
| 诚实边界 | `CARTESIAN_TRANSFORMATION_OPERATOR_3D` 与 `MAPPED_ITEM` 计数后提示；缺 NAUO 时提示方向为推断 |
| 夹具 | 新增 `ext_assembly.step` / `ext_assembly_plain.step` / `ext_assembly_rev.step` |
| CI | 文档校验步骤补 UCRT64 DLL 路径；脚本内强制 UTF-8 输出，修掉 Windows 终端打印中文崩溃 |
| 验证 | 自检 **230 / 230**；GitHub Actions 构建 + 双自检通过；GUI 实拍 `gui_shots_assembly/` |

---

## 本轮：宣称-实现对齐 + 产品化（2026-12-03）

**范围**：审计发现的 4 个 P0 与切片/几何/格式健壮性问题全部修复，并补上连接器开口库、原始坐标导出与 CI。

| 类别 | 改动 |
|---|---|
| P0 | `.usd` 可读（crate 明确报错）；`hole` 孔径逐孔生效；另存为后缀表与过滤器同源；STEP 丢面计数 + HUD 警告 |
| 切片 | 孔环外壳向实体侧偏移（内环 5.2）；偏移自交时逐步减小并回退原轮廓 |
| 几何 | 顶盖增加定位唇边，分件导出自动落床 |
| 格式 | STEP 单位换算（INCH/FOOT/MIL）与装配提示；FBX 父链累加 + 环保护；新增 `ext_inch.step` / `ext_nested.fbx` 夹具 |
| 产品化 | `connectors.h/cpp` 连接器库；`export_original_coords` 开关；`pcb_case --formats`；`tools/check_docs.py`；GitHub Actions |
| 文档 | README / TUTORIAL / HANDOVER 的数量与能力描述统一，自检项数改为「以输出为准」 |

**验证**：`build_mingw.sh` 内嵌自检全绿（0 失败，含新增 12 项专项断言）；`python tools/check_docs.py` 通过；GUI 实拍 `gui_shots_fix1/`。

---

## 本轮：Release v1.0.2（2026-12-02）

**范围**：把 `dev/vdb-usd-mesh-opt` 的改动（USD 导出、保边界简化/角度法线/补洞、`full_check.py`）随两个安装包一起发布。`main` 已快进合并并推送。

- 两个 zip 的 `pcb_case.exe` 替换为 206 项自检通过的最新构建；DLL 依赖闭包重新扫描，GPU 6 个 / Software 18 个，缺失均为 0。
- README 更新为 v1.0.2，列出 USDA/USD/USDZ 导出与网格处理新增能力。
- 链接：https://github.com/hwq-git/pcb_case_tool/releases/tag/v1.0.2

---

## 本轮：USD 导出与网格处理改进（2026-12-02，分支 `dev/vdb-usd-mesh-opt`）

**背景**：按用户要求阅读 OpenVDB / OpenUSD 规范与 MeshLab / meshoptimizer / Fast Quadric Mesh Simplification 算法，检查支持面并尽可能补导出、优化网格处理。自检 **193 → 206** 项。

| 变更 | 文件 / 说明 |
|---|---|
| USD 导出：`saveUSDA` / `saveUSDZ`，写 `points/normals/faceVertexCounts/faceVertexIndices/primvars:st`，`upAxis="Y"` / `metersPerUnit=1` | `usdz_io.cpp` |
| ZIP Store 写出 + CRC32，USDZ 每个文件数据起点 64 字节对齐、USDA 为第一条目 | `ext_common.cpp/h` |
| 写出分派扩展为 9 种格式（+ `.usda` / `.usd` / `.usdz`），保存对话框新增过滤器 | `mesh_io.cpp` |
| 简化颜色 bug：不再把体素簇 ID 当顶点索引取色 | `mesh.cpp` |
| 简化保边界：开放边端点独立聚类，避免孔洞/接缝塌边（MeshLab / meshoptimizer border 思想） | `mesh.cpp` |
| 角度加权重算法线 `computeNormalsAngleWeighted` | `mesh.cpp/h` |
| 显式补洞 `fillMeshHoles`（开放边串环 → 耳切 → 方向校正 → 重算法线，默认不调用） | `mesh.cpp/h` |
| 13 项 USD 往返 / ZIP 结构断言 + 5 项网格处理断言 | `selftest.cpp` |

**VDB 导出结论**：暂不实现。现有 `loadVDB` 是体素立方体表面而非 marching-cubes 等值面；合规 OpenVDB 文件需完整 GridDescriptor→root→internal→leaf 树编码与 level-set 语义，本机无 OpenVDB 库可交叉验证，手写“自产自销”文件不可称为 VDB 导出。详见 `PROJECT_STATUS.md` 3.21。

**验证**：主构建与 `-DPCB_ENABLE_IMGUI=OFF` 均 **206 / 206**；导出的 M3 螺母 USDZ 在 GUI 中正常打开（2623 面，`gui_shots_usd/shot_user_texture.png`）。

---

## 本轮：Release v1.0.1 与依赖补全（2026-12-02）

**现象**：v1.0.0 的两个包漏带 MinGW C++ 运行时 DLL；软件渲染版还漏带 Mesa 依赖链，在未装 MSYS2 的机器上无法启动。

| 变更 | 结果 |
|---|---|
| 用 `objdump -p` 递归计算导入表闭包，按闭包重建两个发布包 | GPU 版 6 个 DLL / 2.3 MB；软件版 18 个 DLL / 53.8 MB |
| 软件版补齐 `libgallium_wgl.dll`、`libLLVM-23.dll`、`libSPIRV-Tools.dll` 等 Mesa 依赖 | 干净 PATH（无 MSYS2）启动实拍正常渲染 |
| 修复 README 中 GPU 包误写 `run_software.bat` 的说明 | 两包说明各自独立 |

**验证**：包内依赖递归扫描缺失为 0；干净 PATH 实拍 `gui_shots_step_back/shot_release_software_clean_path.png` 与本地一致。

---

## 本轮：STEP 跨接缝圆锥面缺面修复（2026-12-02）

**现象**：用户打开 `D:/Backup/Downloads/M3.step`（M3 六角螺母）并转到背面时，一个倒角处有黑色三角缺口。自检 **192 → 193** 项。

**根因**：圆锥面参数域以 2π 为周期。`resolveLoopUV` 把共享三维边投影回参数域时，跨接缝的 u 在 0 与 2π 两侧来回跳，耳切把同一块区域算了两遍；该面 44 个三角形中 31 个法线朝内，被背面剔除。

| 变更 | 文件 |
|---|---|
| 新增 `unwrapLoopU`：按相邻点把 u 展开到连续分支（差值归一到 ±π），闭合点相差 2π 时也去重 | `step_io.cpp` |
| 新增“外表面朝内三角形 = 0”断言（修复前 31，修复后 0；孔壁 980 个朝内三角形按半径排除） | `selftest.cpp` |
| 新增 `step_back` 实拍场景（背面视角） | `gui_capture.py` |

**验证**：主构建与 `-DPCB_ENABLE_IMGUI=OFF` 降级构建均 **193 / 193**；`gui_shots_step_back/` 三视角截图无缺面，体积 44.9 → 47.2 mm³。

---

## 本轮：交接文档与 Release v1.0.0（2026-12-01）

- 重写 `HANDOVER.md` 为 `main` 分支接手入口；`PROJECT_STATUS.md` 同步 Git/Release 状态。
- `main` 推送至 `b7dddc5`；创建 Release **v1.0.0**，附 `pcb_case_tool_gpu_v1.0.0.zip` 与 `pcb_case_tool_software_v1.0.0.zip`。
- `release/` 加入 `.gitignore`，打包产物不入库。

---

## 本轮：圆柱孔壁网格补齐（2026-12-01）

**现象**：上一轮正视图不再是锥形，但孔内仍无壁；圆柱面仅剩 3 个退化三角形。IfcOpenShell 的 IFC/STEP 几何由 OpenCascade C++ 网格器生成，本项目借鉴其“按面独立网格化”思路。

| 变更 | 文件 |
|---|---|
| 圆柱面单环、u 跨度约 2π 时按参数域矩形网格生成三角形，按面朝向调整绕序 | `step_io.cpp` |
| 新增“孔壁三角形数量/朝向”断言 | `selftest.cpp` |

**验证**：主构建与 `-DPCB_ENABLE_IMGUI=OFF` 均 **192 / 192**；斜视与正视实拍均可见孔内壁。自检 **191 → 192** 项。

---

## 本轮：参考 assimp / tinygltf / IfcOpenShell 审计格式（2026-12-01）

**现象**：上一轮 STEP 修复后，M3 螺母正视图的中心孔壁仍收成锥形。自检 **182 → 191** 项。

| 变更 | 文件 |
|---|---|
| 公共耳切：严格内部判定、预剔除共线点、反向索引映射修正；孔壁不再退化为扇形锥面 | `ext_common.cpp` |
| glTF accessor 统一分量读取 + sparse 覆盖；新增 TRIANGLE_STRIP / TRIANGLE_FAN 展开 | `gltf_io.cpp` |
| FBX GlobalSettings 的 UnitScaleFactor / UpAxis；DAE `<unit meter>` / `up_axis`；USD `metersPerUnit` / `upAxis` | `fbx_io.cpp`、`dae_io.cpp`、`usdz_io.cpp` |
| 9 项专项断言 + `step_front` GUI 实拍场景 | `selftest.cpp`、`gui_capture.py` |

**验证**：主构建与 `-DPCB_ENABLE_IMGUI=OFF` 降级构建均 **191 / 191**；`gui_shots_step/shot_step_front.png` 显示贯通圆孔、无锥形汇聚。

---

## 本轮：STEP B-rep 曲面导入修复（2026-12-01）

**现象**：打开真实的 M3 六角螺母 STEP（`D:/Backup/Downloads/M3.step`）时模型碎成尖片，中心孔、倒角全部丢失。自检 **178 → 182** 项。

| 变更 | 文件 |
|---|---|
| 复杂实体扫描、PLANE/圆柱/圆锥参数曲面、PCURVE（LINE/CIRCLE/B 样条）采样、有理权重与 VECTOR 方向 | `step_io.cpp` |
| 外环+内环带孔面三角化（无重复点桥接）、SEAM_CURVE 双 PCURVE、周期退化修正、共享三维边缓存消除黑缝 | `step_io.cpp` |
| 保留 POLY_LOOP 三维兜底（旧 `ext_demo.step` 夹具） | `step_io.cpp` |
| 4 项 B-rep 专项断言：加载 / 尺寸 / 体积 / 中心孔 | `selftest.cpp` |
| 用户文件副本作为回归夹具 + GUI 实拍 | `step_brep_m3.step`、`gui_shots_step/shot_user_texture.png` |

**验证**：主构建与 `-DPCB_ENABLE_IMGUI=OFF` 降级构建均 **182 / 182**；GUI 实拍中六角外形、圆锥倒角、中心孔内壁连续完整。
**限制**：仍不读 B_SPLINE_SURFACE / NURBS 曲面、动画与完整材质，STEP 依旧只读。

---

## 本轮：新增 FBX / DAE / STEP / USDZ / VDB 只读支持（2026-11-28）

读取格式从 6 种扩到 **12 种**，导出仍为原 6 种；自检 **165 → 178** 项。

| 变更 | 文件 |
|---|---|
| 公共底座：zlib 解压（FBX 压缩数组 / ZIP / VDB）、ZIP 中央目录读取、轻量 XML 解析、多边形耳切三角化 | `ext_common.h/cpp`、`CMakeLists.txt`（链接 ZLIB） |
| FBX 7.x 二进制 + ASCII 静态网格：Vertices / PolygonVertexIndex、LayerElement UV/Normal/Color、Model 变换与 Connections | `fbx_io.cpp` |
| COLLADA 1.4/1.5：source/accessor、triangles/polylist/polygons、节点 matrix/TRS、diffuse 颜色与贴图 | `dae_io.cpp` |
| STEP AP203/214 平面面片：实体扫描、POLY_LOOP / EDGE_LOOP 顶点环、耳切三角化、简单颜色 | `step_io.cpp` |
| USDZ：ZIP 解包 + USDA 文本层 Mesh（points / faceVertexIndices / UV / xformOp）；裸 `.usda` 同路径；USDC 明确报错 | `usdz_io.cpp` |
| OpenVDB 二进制 FloatGrid：头 / grid index / leaf mask + 值解压，输出体素外表面（跳过内部面） | `vdb_io.cpp` |
| 统一分派、文件对话框过滤器、帮助文本、独立贴图 flipV 按 DAE/FBX/USD 约定处理 | `mesh_io.cpp`、`model_manager.cpp`、`main.cpp` |
| 五份回归夹具 + 13 项专项断言（格式列表、五格式加载、包围盒/法线、DAE UV、未知扩展名） | `ext_demo.*`、`selftest.cpp` |

**验证**：主构建与 `-DPCB_ENABLE_IMGUI=OFF` 降级构建均 **178 / 178**；GUI 实拍 `gui_shots_ext/shot_user_texture.png`（五模型并排）与 `single_*.png`（逐格式）。
**限制**：新格式只进不出；FBX 不含 6.x / 骨骼动画，STEP 不含曲面 B-rep，USDZ 不含 USDC，VDB 不做等值面且不支持 blosc。

---

## 本轮：OBJ 贴图位置修复（2026-11-28，已提交 `45cac05`）

**现象**：用户哪吒手办 OBJ + 独立贴图 `material_0.png` 加载后贴图位置完全错乱、出现红黑乱色块。自检 **158 → 165** 项，全通过。

| 变更 | 文件 |
|---|---|
| `loadOBJ` 无条件保留 `vt` 原始 UV（原先绑在 `anyTex` 上，缺 MTL 时全丢）；顶点无 `vt` 索引记 -1 而非误用 0；`texId` 仍只在 `anyTex` 时写入 | `mesh.cpp` |
| 修正 V 方向：OBJ/Blender UV 原点在左下需翻转，`map_Kd` 贴图改回 `flipY=true`；新增 `textureNeedsFlipV()`，独立贴图按目标模型格式决定（obj=true / gltf,glb=false） | `mesh.cpp`, `model_manager.cpp` |
| 新增 7 项专项断言：缺 MTL 保留 UV、不误判含贴图、独立贴图沿用原始 UV、OBJ+独立图片翻转、GLB+独立图片不翻转；更新 OBJ MTL `flipY=true` 断言 | `selftest.cpp` |

**验证**：主构建 **165 / 165**；GUI 实拍 `gui_shots_nezha/final2.png`（哪吒正面：黑发双丸子头、清晰五官、金色铠甲、红色混天绫、火尖枪、莲花底座全部正确），`regression_swimsuit.png`（泳装 GLB 未受影响）。

---

## 上一轮：贴图颜色 / UV 修复（2026-11-27 晚，已提交 `557dde4`）

**现象**：用户 GLB（泳装角色 + 伞）贴图发白、伞橙色扇形位置与在线查看器相反；模型与图片分开时 UV 看起来完全错乱。自检 **157 → 158** 项，全通过。

| 变更 | 文件 |
|---|---|
| 纹理改用 `GL_SRGB8_ALPHA8` 上传，避免 sRGB  texel 被当作线性色后又做一次 gamma 输出 | `main.cpp` |
| 取消 glTF 贴图多余的 V 翻转：stb 解码首行即图片顶行，直接上传后 v=0 已对应顶行 | `gltf_io.cpp` |
| `simplifyMesh` 改为逐顶点保留 UV / texId，防止超过 4 万面后每个三角形塌成单色块 | `mesh.cpp` |
| `baseColorFactor` 调制 `COLOR_0`；UV / COLOR_0 / JOINTS_0 / WEIGHTS_0 按 `accessor.normalized` 归一化；外部 `.bin` / 图片 URI 做百分号解码 | `gltf_io.cpp` |
| 新增「简化后逐顶点 UV 保持不同」断言；`gui_capture.py` 增加 `user_texture` 场景（环境变量 `PCB_CAPTURE_FILES` 指定模型 + 贴图路径） | `selftest.cpp`, `gui_capture.py` |

**验证**：主构建与 `-DPCB_ENABLE_IMGUI=OFF` 降级构建均 **158 / 158**（当时数字）。GUI 实拍 `gui_shots_texture_fix/shot_angle2.png`（正面）中泳装、伞橙色扇形的位置与用户参考图一致，颜色不再发白。

---

## 上一轮：打开 3D 文件时支持贴图（已提交 `a484861`）

**能力**：查看带贴图的 glTF/GLB 与 OBJ+MTL 时直接显示基础色贴图；也可把图片文件与 3D 模型一起选中/拖入，作为显式贴图套到模型上。自检 **145 → 157** 项，全通过。

| 变更 | 文件 |
|---|---|
| vendored `stb_image.h` v2.34（public domain），新增 `texture_io.cpp/h` 解码 PNG/JPEG/BMP/TGA/GIF/PNM/PSD/PIC/HDR 为 RGBA8，可在无头自检中运行 | `third_party/stb/`, `texture_io.cpp/h`, `CMakeLists.txt` |
| `Mesh` 增加逐顶点 UV / 贴图索引与贴图列表；`mergeMesh` 去重重映射、`simplifyMesh` 简化后保留 UV / 贴图，独立图片按 XZ 包围盒生成平面 UV | `mesh.h/cpp`, `texture_io.cpp` |
| glTF/GLB 解析 `images`（外部 uri / data URI / bufferView）、`textures`、`materials.baseColorTexture`，读 `TEXCOORD_0`，`baseColorFactor` 作为调制色；GLB 内嵌 PNG 与 `.gltf` 同目录 JPG 均已实测 | `gltf_io.cpp` |
| OBJ 解析 `vt` 与 MTL `map_Kd`；文件对话框过滤器加入图片类型，命令行/拖放支持「模型 + 图片」一起打开，1 张覆盖全部模型，多张按顺序对应 | `mesh.cpp`, `mesh_io.cpp`, `model_manager.cpp/h`, `main.cpp` |
| 着色器增加 UV 属性与 `sampler2D`，按贴图分组重排索引、逐组绑纹理；当时误判 glTF 贴图需翻转 V（后被本轮修正）、OBJ 不翻转；`C` 键关闭顶点色后贴图仍显示 | `main.cpp` |

**验证**：`./build_mingw.sh` 157/157；`-DPCB_ENABLE_IMGUI=OFF` 降级构建 157/157。GUI 实拍 `gui_shots_texture/shot_gltf.png`、`shot_glb.png`：用户两个角色显示泳装/伞的彩色贴图；`shot_obj.png`：OBJ 四色棋盘；`shot_external.png`：模型 + 独立 PNG 生效。

**限制**：只显示基础色贴图，不读法线/粗糙度/自发光贴图，不播动画；多贴图模型按材质分 draw call，低性能软件渲染下会比纯色慢。

---

## 1. 上一轮：glTF / GLB 蒙皮网格修复（已提交 `acc8e43`）

**现象**：带骨骼的 glTF/GLB 角色能加载（11511 三角形、HUD 面数正确），画面却只有网格地面 —— 模型缩成原点附近约 0.036 单位的极小团块。

**根因**：两个文件的顶点处于**绑定空间**（坐标 0.01 量级），真实形体要靠 `JOINTS_0` / `WEIGHTS_0` 与关节矩阵还原到约 3.5 单位；旧加载器只读 `POSITION/NORMAL`，把骨骼完全忽略。相机最小距离又是 20 单位，于是模型小到亚像素级。

| 变更 | 文件 |
|---|---|
| 读取 `JOINTS_0`（byte 类型）/ `WEIGHTS_0`（归一化）/ `inverseBindMatrices`（MAT4，含 byteStride），按 `关节世界矩阵 × IBM` 在 CPU 上还原静止姿态；每个顶点最多 4 骨权重 | `gltf_io.cpp` |
| 蒙皮网格**不再重复施加节点自身变换**（关节矩阵已含该世界变换，重复会多放大 1.52 倍）；法线改用左上 3×3，避免被节点平移污染 | `gltf_io.cpp` |
| 相机最小距离 20 → 2，并按 `span*1.8` 取景，避免小模型被推远 | `main.cpp` |
| 新增 3 项蒙皮专项断言（合成带骨骼 glTF，关节平移 10 + 网格节点平移 100，验证只应用关节矩阵） | `selftest.cpp` |

**验证**：`./build_mingw.sh` 编译 + **145 / 145** 自检通过；GUI 实拍 `gui_shots_skin/shot_gltf.png`、`shot_glb.png` 中角色清晰可见（伞、人物轮廓完整）。限制：只还原静止姿态，不播放 glTF 动画；贴图显示见第 0 节。

---

## A. 上一轮：dev/3d-slicing（3D 打印切片）

> **分支**：`dev/3d-slicing`　**基线**：`dev/next-stage` / `f1ef23f`

### A.1 一句话摘要

新增**3D 打印切片**：按层高切出截面轮廓，在 3D 视图叠加预览（橙色当前层 / 蓝色相邻层，可翻层），并导出 FDM 可打印的 **G-code**（外壳 + 光栅填充 + 顶底实心 + 挤出量）以及 **SVG / DXF** 叠层轮廓。自检从 121 项扩到 142 项，全通过；GUI 实拍确认轮廓可见、三格式导出成功。

**兼容性提示**：无破坏性变更。旧配置、快捷键、查看/导出/建模流程照旧；切片参数全部注释在 `config.ini` 里，不配置即以默认值工作。

### A.2 变更一览

| # | 变更 | 影响面 | 对应文件 |
|---|---|---|---|
| 1 | 切片引擎（三角-平面求交、轮廓缝合、外壳偏移、扫描线填充） | 新增，零图形依赖 | `slicer.h/cpp` |
| 2 | G-code / SVG / DXF 导出 | 新增三种切片输出 | `slicer.cpp` |
| 3 | GUI 层轮廓预览 + 翻层/重切/导出快捷键 | `main.cpp` 新增 L / F6 / `,` / `.` / P 系列键 | `main.cpp` |
| 4 | ImGui 面板切片参数区 | 面板顶部默认展开，可调参重切、翻层、导出 | `ui_panel.h/cpp` |
| 5 | `slice_*` ini 参数 + 自检 + 实拍 | 配置注释段、21 项专项断言、3 张切片截图 | `config.ini`、`selftest.cpp`、`gui_capture.py`、`gui_shots_slice/` |

### A.3 关键实现与踩坑

- 切片沿模型 **Y 轴**（高度），G-code 中映射为打印机 Z；始终用未简化原始网格。
- **轮廓缝合**：线段端点量化哈希 → 闭环 → 共线化简；闭合时**不重复追加起点**（曾导致偏移角退化）。
- **`SlicePath` 默认 `closed=false`**：默认 true 会让缝合循环第一次迭代就退出，把轮廓拆成 N 段。
- **even-odd 填充**：圆管内孔不会被填充，自检断言中心区无填充线段。
- **尖角偏移限幅**：角平分线法在尖角处限制步长，避免偏移线飞出模型。
- Windows 头文件宏 `near` 污染 → 局部变量改名；G-code 自检的 `sscanf` 偏移需跳过空格与 `E`。
- GUI 实拍「看不到轮廓」是**截图时机 + 检测阈值**问题：实际轮廓 RGB 237/201/95 确实渲染，用像素统计对比开关截图即可确认。

### A.4 验证结果

| 项 | 结果 |
|---|---|
| `./build_mingw.sh` 编译 + 自检 | 通过，**142 / 142**（原 121 + 切片专项 21） |
| 切片正确性 | 盒体 / 圆管（内孔不填）/ 球体裁切均通过；层数与闭合断言通过 |
| G-code | 指令齐全、E 单调递增 >0、文件回读一致 |
| SVG / DXF | 分层 `<g>` / LWPOLYLINE 结构断言通过 |
| GUI 实拍 | `gui_shots_slice/shot_slice.png`：状态栏「切片 54/107 层」、橙色/蓝色轮廓；`shot_slice_export.png`：三格式导出成功 |
| 降级构建 `-DPCB_ENABLE_IMGUI=OFF` | 本轮 142 项全绿，exe 正常生成 |

---

## B. 更早一轮：dev/next-stage（可选 ImGui + 六格式）

> **分支**：`dev/next-stage`　**功能提交**：`ab440cf`　**文档修正**：`946feb5`　**基线**：`c0821b6`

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
