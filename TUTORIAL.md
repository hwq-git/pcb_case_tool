# 配置预设与建模教程

这个工具支持 **5 种形状预设**，通过 INI 文件里的 `shape` 字段切换。
所有示例配置都在项目根目录，直接用 `./run.sh <配置文件>` 打开，改完参数按 **F5** 立即重建。

---

## 一、快速开始

```bash
# 首次编译（已编译过可跳过）；会自动跑一遍无头回归自检（项数以输出为准）
./build_mingw.sh

# 打开某个示例
./run.sh config_sphere.ini
./run.sh config_keycap.ini
./run.sh config_round_cutout.ini

# 不带参数则打开默认的 config.ini（矩形 PCB 外壳）
./run.sh
```

> **务必用 `run.sh` 启动**：脚本里设了 `GALLIUM_DRIVER=llvmpipe`。直接双击 exe 会因 Mesa 走 Vulkan 后端而黑屏。

打开后：左键拖拽转视角、右键平移、滚轮缩放；**F5** 重载配置；**S** 导出 STL、**E** 导出 OBJ、**Ctrl+S** 另存为自定义文件名（共 9 种格式可选：stl/obj/ply/off/glb/gltf/usda/usd/usdz）。按 **I** 可打开 ImGui 参数面板直接改尺寸/颜色，改 ini + F5 的老办法照旧可用。
窗口顶部是模式/文件/面数信息条，底部是最近消息，按 **H** 显示窗口内快捷键面板——不用开控制台也能看到加载和导出结果。

---

## 二、五种形状预设一览

| `shape` 值 | 含义 | 示例配置 | 核心参数 |
|---|---|---|---|
| `box`（默认） | 矩形 PCB 外壳：底板 + 四面墙 + 安装柱 + 顶盖 | `config.ini`、`config_round_cutout.ini` | `board_*`, `wall`, `cutout`, `hole` |
| `sphere` | 球体 | `config_sphere.ini` | `radius`, `segments` |
| `ellipsoid` | 椭球体 | `config_ellipsoid.ini` | `radius_x/y/z`, `segments` |
| `keycap` | 键帽（上小下大的台体） | `config_keycap.ini` | `base_width/depth`, `keycap_height`, `top_scale` |
| `plate` | 带开孔的平板（矩形/圆/椭圆/多边形） | `config_laptop_*.ini`、`config_round_slot.ini` | `plate_width/depth/thick`, `slot`, `round_slot` |

非 `box` 预设下，绿色 PCB 板和黄色元件占位盒会自动隐藏（它们只对盒式外壳有意义）；导出的就是当前形状本身。

---

## 三、逐种详解

### 1. `box` — 矩形 PCB 外壳（默认）

给 PCB 做打印外壳用。参数分三组：

```ini
# 板子尺寸
board_width      = 50.0     # PCB 宽
board_depth      = 30.0     # PCB 深
board_thickness  = 1.6      # 板厚
component_height = 15.0     # 最高元件距板顶的高度（决定内腔高度）
clearance        = 0.8      # 板边到内壁的间隙

# 外壳
wall             = 2.0      # 壁厚
floor            = 2.0      # 底厚
lid              = 2.0      # 顶盖厚
lid_enabled      = 1
posts_enabled    = 1
post_outer_r     = 3.0
post_hole_r      = 1.0

# 安装孔：x, z, 孔径（相对板中心）
hole = -22, -12, 3.2

# 侧壁开孔：面, u中心, 宽度, 底高, 高度
# 面: 0=前(+z) 1=后(-z) 2=左(-x) 3=右(+x)
# u: front/back 用 x 坐标，left/right 用 z 坐标
cutout = 0, -15, 12, 4, 7

# 连接器开口库：型号, 面, u中心, 距盒底高度
# 可用: usb_c / usb_a / micro_usb / mini_usb / hdmi / rj45 / dc5521 / db9
connector_tol = 0.2
connector = usb_c, 0, 0, 6.0
```

`connector` 会按标准面板尺寸自动加 2×`connector_tol` 余量并生成圆角矩形（`dc5521` 为圆形）；型号写错或开口超出墙面会立即报错。

内腔高度 = `floor + board_thickness + component_height + clearance`，改 `component_height` 就能控制盒子高矮。

### 2. `sphere` — 球体

```ini
shape    = sphere
radius   = 20       # 半径；球底贴 y=0，球顶在 y=2*radius
segments = 28       # 经度段数，纬度自动取一半；上限 96
```

三角形数约 `segments × (segments/2) × 2` 再扣掉两极退化面。28 段约 500 面，足够圆滑且老显卡无压力。

### 3. `ellipsoid` — 椭球体

```ini
shape    = ellipsoid
radius_x = 30       # 左右半轴
radius_y = 12       # 上下半轴（底部贴地）
radius_z = 20       # 前后半轴
segments = 28
```

三个半径相等就是球。椭球法线按 `(dx/rx², dy/ry², dz/rz²)` 计算，扁球的高光也是对的。

### 4. `keycap` — 键盘按钮

```ini
shape          = keycap
base_width     = 18
base_depth     = 18
keycap_height  = 9
top_scale      = 0.72   # 顶面收缩比：1.0=直筒，0.5=很斜
```

生成的是四棱台。想做更真实的键帽（圆角、碗形顶面）目前做不到，但作为按钮底座/键帽粗胚够用。

### 5. `plate` — 带开孔的平板（笔记本外壳面）

```ini
shape       = plate
plate_width = 340
plate_depth = 240
plate_thick = 2

# 矩形槽: slot = 中心x, 中心z, 孔宽, 孔深（相对板中心）
slot = 0, -10, 300, 170

# 圆孔 / 椭圆孔 / 多边形孔（可同时使用多个）
round_slot   = -55, 0, 22, 32
ellipse_slot = 0, 0, 40, 15, 32
poly_slot    = 40,-30, 70,-30, 85,0, 70,30, 40,30, 25,0
```

开孔用**轮廓条带化**实现：把板按轮廓顶点的 x 坐标切成竖条，每条里孔的上下边界是直线段，据此生成带斜面的六面体，绕开 CSG 布尔运算。超出板边界的孔会自动裁剪，重叠的孔会合并。

---

## 四、轮廓开孔（圆 / 椭圆 / 异形）

`cutout` / `slot` 是旧的矩形语法，继续支持；下面 6 个新键用来开非矩形孔。

### 侧壁（仅 `box` 生效）

```ini
# 面: 0=前(+z) 1=后(-z) 2=左(-x) 3=右(+x)
# u: front/back 是 x 坐标，left/right 是 z 坐标；高度从盒底 y=0 算起
round_cutout   = 面, u中心, 高度中心, 半径 [, 段数]
ellipse_cutout = 面, u中心, 高度中心, 水平半径, 垂直半径 [, 段数]
poly_cutout    = 面, u1,高度1, u2,高度2, u3,高度3, ...   # 至少 3 个点
```

### 平板（仅 `plate` 生效）

```ini
round_slot     = 中心x, 中心z, 半径 [, 段数]
ellipse_slot   = 中心x, 中心z, x半径, z半径 [, 段数]
poly_slot      = x1,z1, x2,z2, x3,z3, ...                # 至少 3 个点
```

现成示例可以直接跑：

```bash
./run.sh config_round_cutout.ini   # 前面圆孔 + 后面长圆孔 + 右面三角孔 + 左面矩形孔
./run.sh config_round_slot.ini     # 平板圆孔 + 六边形孔 + 矩形槽
```

**段数怎么选**：圆孔用 `seg` 段正多边形近似，默认取 `segments`（24），可在每行最后一位单独指定，范围 6~96。
`seg=32` 时肉眼已经很圆，三角形数也只增加几百；`seg=64` 适合打印精度要求高的场合。
注意这是**多边形孔壁，不是数学上的圆弧曲面**——想要真圆弧仍需外部建模软件。

**轮廓方向**：`poly_*` 的顶点按顺时针或逆时针给都行，程序用竖直线截面的外包区间判断开孔区域，
所以适合凸轮廓；凹多边形会被填平凹陷处。多个孔可以叠加，重叠部分自动合并。

---

## 五、笔记本 A/B/C/D 面示例对照

| 面 | 配置文件 | 开孔设计 |
|---|---|---|
| **A 面**（顶盖外侧） | `config_laptop_a.ini` | 无孔，完整平板 |
| **B 面**（屏幕面） | `config_laptop_b.ini` | 屏幕开口 + 摄像头孔 |
| **C 面**（键盘面） | `config_laptop_c.ini` | 键盘开口 + 触控板开口 + 电源键孔 |
| **D 面**（底面） | `config_laptop_d.ini` | 四个脚垫孔 + 两条散热格栅 |

四份配置都是 340×240×2 mm 的典型 14 寸笔记本尺寸。改 `plate_width/depth/thick` 就能换成你自己的机器。

---

## 六、坐标系

- 原点在模型**水平中心**；X 向右、Z 向前、Y 向上。
- `plate` / `keycap` 的底面都贴在 `y = 0`，球和椭球也一样（中心高度等于 Y 半轴）。
- `slot` / `round_slot` / `poly_slot` 的 x、z 是**相对板中心**的偏移，不是绝对坐标。
- 侧壁孔的「高度」是从盒底 `y=0` 起算的绝对高度，不是相对墙底。
- 所有尺寸单位都是 **mm**，导出的 STL 不需要缩放，直接进切片软件。

---

## 七、查看、导出与分件

### 多文件查看

把多个 3D 模型一起拖进窗口（或按 **O** 多选打开），支持 STL / OBJ / PLY / OFF / glTF / GLB / FBX / DAE / STEP / STP / USDZ / USDA / USD / VDB（FBX / DAE / STEP / VDB 只读），模型会沿 X 轴并排摆放：

| 按键 | 作用 |
|---|---|
| `[` / `]` | 只看上一个 / 下一个模型（相机自动取景） |
| `A` | 显示全部 |
| `F5` | 清空已加载模型，回到建模模式 |

超过 4 万面的模型会自动简化**仅用于显示**，底部消息栏会显示「原始 → 显示」面数；导出时写回的是**未简化的原始网格**，不会丢失细节。

### 导出

| 按键 | 建模模式 | 查看模式 |
|---|---|---|
| `S` | `case_output.stl`（整体外壳） | `model_export.stl`（导入模型） |
| `E` | `case_output.obj` | `model_export.obj` |
| `Shift+S` | `case_bottom.stl` + `case_lid.stl` | 提示「只适用于建模模式」 |
| `Shift+E` | `case_bottom.obj` + `case_lid.obj` | 同上 |
| `Ctrl+S` | 弹出另存为对话框，自选文件名与 `.stl` / `.obj` / `.ply` / `.off` / `.glb` / `.gltf` | 同左 |

`lid_enabled = 0` 时只导出底盒，消息栏会明确提示。分件导出保留各自的原始高度位置，打印后可直接组装。

### 颜色渲染

**自建几何的颜色**（写进 ini，按 F5 生效；可写 `#RRGGBB` 或 `r,g,b`，后者支持 0..1 与 0..255）：

```ini
case_color    = #7B61FF
board_color   = #16A34A
keepout_color = #F59E0B
model_color   = #38BDF8
grid_color    = #3F3F52
```

完整示例：`./run.sh config_colors.ini`。不写这些字段时沿用程序默认配色，旧配置完全兼容。

**导入模型的颜色**：OBJ 的 `v x y z r g b` 顶点色优先；没有顶点色时用同目录 `.mtl` 的 `newmtl` / `Kd`（配合 `usemtl`）。按 **C** 在「模型自带颜色」与「ini 统一颜色」之间切换，顶部消息会提示当前状态。

- 演示：`test_color_model.obj` + `test_color_model.mtl`（MTL 材质色）、`test_vertex_color.obj`（顶点色）。
- 导出 OBJ 时颜色写成 `v x y z r g b`，本工具回读无损；STL 不保存颜色。
- 支持 MTL `map_Kd` 与 glTF 基础色贴图；不支持法线贴图等完整 MTL 材质；大网格简化后颜色按三角形取均值。

---

## 八、3D 打印切片

工具内置了一个轻量切片器，可在导出模型前先看看「每一层长什么样」，也能直接生成 FDM 打印机可读取的 G-code。

### 快捷键

| 按键 | 功能 |
|---|---|
| **L** | 首次自动生成切片；之后开关层轮廓预览 |
| **F6** | 用当前参数重新切片（改了 ini 后需先按 F5 才会重读切片参数） |
| **,** / **.** | 切片上一层 / 下一层 |
| **P** | 导出 `slice_output.gcode` |
| **Shift+P** / **Ctrl+Shift+P** | 导出 `slice_output.svg` / `slice_output.dxf` 叠层轮廓 |

按 **L** 后默认停在中间层：模型腰部会出现橙色轮廓（当前层）和蓝色轮廓（相邻层），顶部状态栏显示 `切片 n/N 层`。用 `,` / `.` 翻层，能直观检查开孔、安装柱在某一高度是否切对。

### 切片参数

在 `config.ini` 里加（全部可选，注释掉即用默认值）：

```ini
slice_layer_height = 0.20    # 层高 mm
slice_line_width   = 0.40    # 挤出线宽 / 喷嘴直径 mm
slice_shells       = 2       # 外壳圈数
slice_infill       = 0.20    # 填充密度 0..1（0=空心，1=实心）
slice_angle        = 45      # 填充线角度（度）
slice_solid_layers = 3       # 顶/底实心层数
slice_filament     = 1.75    # 耗材直径 mm
slice_print_speed  = 60      # 打印速度 mm/s
slice_travel_speed = 120     # 空驶速度 mm/s
slice_hotend_temp  = 200     # 喷头温度 °C
slice_bed_temp     = 60      # 热床温度 °C
slice_center_xy    = 1       # G-code 中把模型 XY 中心移到 (0,0)
```

改完按 **F5** 重读配置；或按 **I** 打开 ImGui 面板，在顶部「3D 打印切片」区直接调参并点「应用参数并重新切片」。面板里还有预览层滑块与三个导出按钮。

### 输出说明

- **G-code**：模型 Y 轴 → 打印机 Z 轴，模型 X/Z → 打印机 X/Y；使用毫米、绝对挤出（M82）、显式回零（G28）、`;LAYER:n` 层标记和结束 M84。含外壳偏移圈、光栅填充和顶底实心层，挤出量按耗材截面积换算。
- **SVG / DXF**：每层一个图层，只有轮廓线，没有填充；适合激光切割亚克力板再叠层，或在矢量软件里检查截面。
- 切片用的是**未简化的原始网格**：导入大模型时显示会被简化，但打印精度不受影响。
- 这是实用子集，不是完整切片器：没有回抽、多材料、支撑，填充为单向光栅。生产打印前建议在 Cura / PrusaSlicer 里核对参数。

---

## 九、标准工作流

1. 复制一份示例配置：`cp config_laptop_c.ini my_case.ini`
2. 用文本编辑器改尺寸和孔位，保存。
3. `./run.sh my_case.ini` 打开，或运行中按 **F5** 热重载（前提是启动时指定了这份配置）。
4. 转视角检查：孔位对不对、边界有没有切歪、模型是否包住想装的东西。
5. 按 **S**（或 **Shift+S** / **Ctrl+S**）导出，扔进 Cura / PrusaSlicer 切片打印。

快捷键：左键转 / 右键平移 / 滚轮缩放 / **F5** 重载 / **O** 打开 / **[ ]** 切换模型 / **A** 全部 /
**S E** 导出 / **Shift+S Shift+E** 分件 / **Ctrl+S** 另存为 / **I** ImGui 参数面板 / **C** 颜色开关 / **W** 线框 / **B** PCB 板 /
**K** 元件盒 / **G** 网格 / **R** 重置相机 / **H** 窗口内帮助 / **L F6 , .** 切片 / **P** 切片导出（见第八节）。

---

## 十、常见问题

**Q：按 F5 后没变化？**
先确认窗口顶部信息条显示的是你改的那份配置（命令行传的路径）。不带参数启动时 F5 永远重载 `config.ini`。

**Q：开孔没出现 / 孔被切歪？**
检查孔是否完全落在板/墙范围内，超出部分会被裁剪。`slot` 的四个数顺序是 `中心x, 中心z, 宽, 深`，写反了孔会跑到奇怪的位置。侧壁孔的「高度」是从盒底起算的绝对值。

**Q：圆孔看着有棱角？**
把该行最后的段数调大（如 48、64），或改全局 `segments`。圆孔本来就是正多边形近似，不是圆弧曲面。

**Q：拖入 OBJ 报"未找到面(f)定义"？**
两种可能：

1. **文件本身不是 3D 模型**。`.obj` 同时也是 C/C++ 编译产生的目标文件扩展名——编译出来的 `.obj` 是二进制，不是网格。用记事本打开真正的 OBJ 模型，应能看到 `v`、`f` 开头的文本行。
2. **路径含中文导致打不开（已修复）**。早期版本按 GBK 解释 GLFW 传来的 UTF-8 路径，中文目录下会报这个错。现在文件打开统一走 UTF-8→宽字符转换，含中文/空格的路径都能正常加载。

本工具支持标准 `v` / `vn` / `f`（含 `v/vt/vn`、`v//vn` 写法）、四边形面自动三角化、UTF-8 BOM 和 CRLF 换行，也支持 ZBrush 导出的 `f 1 2 3` 纯顶点索引格式。项目根目录的 `test_model.obj` 是现成的低模钻石，可直接拖进去验证。

**Q：大模型（雕刻/手办）加载很慢或卡顿？**
程序会自动简化超过 4 万三角形的网格：用顶点聚类把相邻顶点合并，保留整体轮廓后再显示。例如 67 万面的手办会简化到约 6 万面，在这台机器的软件渲染下可流畅旋转查看。这是**仅显示用的简化**，不会写回文件；按 `S` 导出时写出的是未简化的原始网格。

**Q：能开圆孔吗？**
能。用 `round_cutout` / `ellipse_cutout` / `poly_cutout`（侧壁）和 `round_slot` / `ellipse_slot` / `poly_slot`（平板），见第四节。实现方式是轮廓条带化，不引入 CSG 库；代价是孔壁为多边形近似。

**Q：为什么导出后切片软件说模型有重叠面？**
分段墙在相邻条带之间仍会产生少量共面/内部重叠面，切片软件一般会自动处理。如果介意，导出后用 Meshmixer / Netfabb 做一次修复即可。

**Q：能改导出文件名、导出 OBJ、只导出顶盖吗？**
都能：`Ctrl+S` 自选文件名与格式；`E` / `Shift+E` 导出 OBJ；`Shift+S` 分件导出底盒与顶盖。导入的模型也能导出（`S` / `E` / `Ctrl+S`）。

**Q：控制台中文显示成乱码（如"鍔犺浇澶辫触"）？**
程序启动时已自动切换到 UTF-8 输出。若仍乱码，在终端先执行 `chcp 65001` 再运行。其实不看控制台也行——窗口底部消息栏会显示同样的信息。

**Q：ImGui 面板改了参数，怎么保存？**
面板只把参数应用到当前内存，不会写回 ini。要固化就手动把数值填回 `config.ini`；想放弃面板改动，点「从 ini 重载」或按 F5。编译时加 `-DPCB_ENABLE_IMGUI=OFF` 可完全去掉面板，快捷键和 ini 方案不受影响。

**Q：PLY / OFF / glTF / GLB 都能读些什么？**
PLY 支持 ASCII 与 binary_little_endian；OFF 支持 OFF/COFF/NOFF；glTF 2.0 支持 `.gltf`（内嵌 base64 或同目录 `.bin`）与 `.glb`，读取 POSITION/NORMAL/COLOR_0、TEXCOORD_0、索引、节点变换与 CPU 蒙皮静止姿态；导出侧六种格式全支持。查看时显示 glTF 基础色贴图（外部图片 / data URI / GLB 内嵌）、OBJ+MTL `map_Kd`；也可把图片和模型一起选中/拖入，图片作为显式贴图。法线贴图、骨骼动画、多场景与 PLY 贴图导出不支持。PLY 导出为 ASCII。`demo_model.*` 是同一模型的四份演示文件，`test_texture.obj/.mtl/.png` 是贴图演示。

扩展格式直接用 **O** 或拖放打开即可，和旧格式一样参与并排、切换、简化显示与切片；其中 FBX / DAE / STEP / VDB **只读**，USD（.usda / 文本 .usd / .usdz）可另存为。能力边界：FBX 仅 7.x 静态网格（无动画）；DAE 读几何、节点变换与 `<unit>/<up_axis>`；STEP 支持平面 / 圆柱 / 圆锥 / 球面 / 环面 / **B 样条曲面**（含 NURBS 权重，SolidWorks 简单实体与 AP214 复杂实体两种写法）B-rep 面与内孔，装配体的零件位姿按 `ITEM_DEFINED_TRANSFORMATION` 应用并逐实例展开（已在真实 SolidWorks 2019 英寸装配体上核对）；仍不读 `BEZIER_SURFACE`，真丢面时会明确报出数量；USDZ 需含 USDA 文本层；VDB 输出体素立方体表面。项目根目录的 `ext_demo.*` 是这五种格式的现成测试文件。

**Q：按 L 后状态栏显示「切片 n/N 层」，但看不到轮廓线？**
首次切片默认落在中间层，轮廓是贴着模型表面的细线（当前层橙色 / 相邻层蓝色），转个视角看模型侧面腰部更容易发现。按 `,` / `.` 翻层能看到轮廓上下移动。若确实没有，检查底部消息栏有没有「切片层轮廓预览: 开」——没有的话再按一次 L。

**Q：G-code 能直接拿去打印吗？**
它是可打印的几何骨架：坐标、层高、外壳、填充、顶底实心和挤出量都已生成，但不含回抽、支撑、多材料，填充层间也不交替角度。建议先在 Cura / PrusaSlicer 里核对温度与速度等工艺参数，别直接用于生产件。

**Q：为什么切片导出的 G-code 和模型方向对不上？**
本工具把模型 **Y 轴当高度**，映射到打印机 **Z 轴**（模型 X/Z → 打印机 X/Y）。如果模型在别的软件里是 Z 轴朝上，导入前需要先旋转，让高度方向落在 Y 轴上。

**Q：SVG / DXF 和 G-code 有什么区别？**
G-code 是给 FDM 打印机的完整工具路径（含填充与挤出量）；SVG / DXF 只有每层轮廓线，没有填充，适合激光切割亚克力板叠层或在矢量软件里检查截面。三者都由同一次切片生成，按 P / Shift+P / Ctrl+Shift+P 分别导出。
