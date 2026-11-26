# 配置预设与建模教程

这个工具现在支持 **5 种形状预设**，通过 INI 文件里的 `shape` 字段切换。
所有示例配置都在项目根目录，直接用 `./run.sh <配置文件>` 打开，改完参数按 **F5** 立即重建。

---

## 一、快速开始

```bash
# 首次编译（已编译过可跳过）
./build_mingw.sh

# 打开某个示例
./run.sh config_sphere.ini
./run.sh config_keycap.ini
./run.sh config_laptop_c.ini

# 不带参数则打开默认的 config.ini（矩形 PCB 外壳）
./run.sh
```

> **务必用 `run.sh` 启动**：脚本里设了 `GALLIUM_DRIVER=llvmpipe`。直接双击 exe 会因 Mesa 走 Vulkan 后端而黑屏。

打开后：左键拖拽转视角、右键平移、滚轮缩放；**F5** 重载配置；**S** 导出当前模型为 `case_output.stl`。

---

## 二、五种形状预设一览

| `shape` 值 | 含义 | 示例配置 | 核心参数 |
|---|---|---|---|
| `box`（默认） | 矩形 PCB 外壳：底板 + 四面墙 + 安装柱 + 顶盖 | `config.ini` | `board_*`, `wall`, `cutout`, `hole` |
| `sphere` | 球体 | `config_sphere.ini` | `radius`, `segments` |
| `ellipsoid` | 椭球体 | `config_ellipsoid.ini` | `radius_x/y/z`, `segments` |
| `keycap` | 键帽（上小下大的台体） | `config_keycap.ini` | `base_width/depth`, `keycap_height`, `top_scale` |
| `plate` | 带矩形开孔的平板 | `config_laptop_*.ini` | `plate_width/depth/thick`, `slot` |

非 `box` 预设下，绿色 PCB 板和黄色元件占位盒会自动隐藏（它们只对盒式外壳有意义）；导出的 STL 就是当前形状本身。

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
```

内腔高度 = `floor + board_thickness + component_height + clearance`，改 `component_height` 就能控制盒子高矮。

### 2. `sphere` — 球体

```ini
shape    = sphere
radius   = 20       # 半径；球底贴 y=0，球顶在 y=2*radius
segments = 28       # 经度段数，纬度自动取一半；上限 96
```

三角形数约 `radius` 无关、`segments` 决定：`segments × (segments/2) × 2` 再扣掉两极退化面。28 段约 500 面，足够圆滑且老显卡无压力。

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

# 格式: slot = 中心x, 中心z, 孔宽, 孔深（相对板中心，单位 mm）
slot = 0, -10, 300, 170
```

开孔用**分段切割**实现：把板按孔的边界切成若干矩形段，每段生成一个盒子，绕开 CSG 布尔运算。开孔超出板边界的部分会自动裁剪；重叠的孔会合并。

---

## 四、笔记本 A/B/C/D 面示例对照

| 面 | 配置文件 | 开孔设计 |
|---|---|---|
| **A 面**（顶盖外侧） | `config_laptop_a.ini` | 无孔，完整平板 |
| **B 面**（屏幕面） | `config_laptop_b.ini` | 屏幕开口 + 摄像头孔 |
| **C 面**（键盘面） | `config_laptop_c.ini` | 键盘开口 + 触控板开口 + 电源键孔 |
| **D 面**（底面） | `config_laptop_d.ini` | 四个脚垫孔 + 两条散热格栅 |

四份配置都是 340×240×2 mm 的典型 14 寸笔记本尺寸。改 `plate_width/depth/thick` 就能换成你自己的机器。

---

## 五、坐标系

- 原点在模型**水平中心**；X 向右、Z 向前、Y 向上。
- `plate` / `keycap` 的底面都贴在 `y = 0`，球和椭球也一样（中心高度等于 Y 半轴）。
- `slot` 的 x、z 是**相对板中心**的偏移，不是绝对坐标。
- 所有尺寸单位都是 **mm**，导出的 STL 不需要缩放，直接进切片软件。

---

## 六、标准工作流

1. 复制一份示例配置：`cp config_laptop_c.ini my_case.ini`
2. 用文本编辑器改尺寸和孔位，保存。
3. `./run.sh my_case.ini` 打开，或运行中按 **F5** 热重载（前提是启动时指定了这份配置）。
4. 转视角检查：孔位对不对、边界有没有切歪、模型是否包住想装的东西。
5. 按 **S** 导出 `case_output.stl`，扔进 Cura / PrusaSlicer 切片打印。

快捷键：左键转 / 右键平移 / 滚轮缩放 / **F5** 重载 / **S** 导出 / **W** 线框 / **B** PCB 板 / **K** 元件盒 / **G** 网格 / **R** 重置相机 / **H** 帮助。

---

## 七、常见问题

**Q：按 F5 后没变化？**
先确认窗口标题栏显示的是你改的那份配置（命令行传的路径）。不带参数启动时 F5 永远重载 `config.ini`。

**Q：开孔没出现 / 孔被切歪？**
检查孔是否完全落在板范围内，超出部分会被裁剪。`slot` 的四个数顺序是 `中心x, 中心z, 宽, 深`，写反了孔会跑到奇怪的位置。

**Q：拖入 OBJ 报"未找到面(f)定义"？**
两种可能：

1. **文件本身不是 3D 模型**。`.obj` 同时也是 C/C++ 编译产生的目标文件扩展名——编译出来的 `.obj` 是二进制，不是网格。用记事本打开真正的 OBJ 模型，应能看到 `v`、`f` 开头的文本行。
2. **路径含中文导致打不开（已修复）**。早期版本按 GBK 解释 GLFW 传来的 UTF-8 路径，中文目录下会报这个错。现在文件打开统一走 UTF-8→宽字符转换，含中文/空格的路径都能正常加载。

本工具支持标准 `v` / `vn` / `f`（含 `v/vt/vn`、`v//vn` 写法）、四边形面自动三角化、UTF-8 BOM 和 CRLF 换行，也支持 ZBrush 导出的 `f 1 2 3` 纯顶点索引格式。项目根目录的 `test_model.obj` 是现成的低模钻石，可直接拖进去验证。

**Q：大模型（雕刻/手办）加载很慢或卡顿？**
程序会自动简化超过 4 万三角形的网格：用顶点聚类把相邻顶点合并，保留整体轮廓后再显示。例如 67 万面的手办会简化到约 6 万面，在这台机器的软件渲染下可流畅旋转查看。加载时控制台会打印 `原面数 → 简化后面数`。这是**仅显示用的简化**，不会写回文件——原始模型文件保持不动。

也可以直接用命令行打开模型：`./run.sh "路径/模型.obj"`（路径含中文/空格时用引号）。

**Q：能开圆孔吗？**
暂时不行。`box` 的 `cutout` 和 `plate` 的 `slot` 都只支持矩形。圆形开孔需要真正的 CSG 或轮廓布尔，是后续可加的功能。

**Q：球体/椭球看着有棱角？**
把 `segments` 调大（如 48）。这台机器的软件渲染上限建议不超过 96。

**Q：为什么导出后切片软件说模型有重叠面？**
`box` 的分段墙算法会产生少量内部重叠面，切片软件一般会自动处理。如果介意，导出后用 Meshmixer / Netfabb 做一次修复即可。

**Q：控制台中文显示成乱码（如"鍔犺浇澶辫触"）？**
程序启动时已自动切换到 UTF-8 输出。若仍乱码，在终端先执行 `chcp 65001` 再运行。
