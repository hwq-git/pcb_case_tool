# PCB Case Tool

一个轻量级 3D 工具：**查看 STL/OBJ 文件** + **参数化建模并导出 STL 用于 3D 打印**。
内置 5 种形状预设：矩形 PCB 外壳、球体、椭球体、键盘按钮、带开孔平板（笔记本 A/B/C/D 面）。

纯 C++（无 C++11 以上特性、无第三方 UI 库），复用自 `blackhole_simulation` 的 Vec3/Mat4 与轨道相机。
在 i3-2370M + Intel HD 3000 老机器上通过 Mesa llvmpipe 软件渲染流畅运行。

## 快速开始

```bash
# 编译
./build_mingw.sh

# 运行（llvmpipe 软件渲染）
./run.sh

# 也可带配置文件启动（内置多种示例）
./run.sh config_sphere.ini
./run.sh config_laptop_c.ini
./run.sh my_config.ini

# 直接打开 3D 模型（路径含中文/空格时用引号）
./run.sh "D:/模型/悟空.obj"
```

## 操作

| 按键 | 功能 |
|---|---|
| 左键拖拽 | 旋转视角 |
| 右键拖拽 | 平移视角 |
| 滚轮 | 缩放 |
| **F5** | 重载 `config.ini` 并重建外壳（改参数后按这个） |
| **拖放文件** | 直接把 STL/OBJ 拖进窗口打开查看 |
| **S** | 导出当前外壳为 `case_output.stl` |
| W | 线框 / 实体切换 |
| B | 显示 / 隐藏 PCB 板（绿色） |
| K | 显示 / 隐藏元件占位盒（黄色） |
| G | 显示 / 隐藏地面网格 |
| R | 重置相机 |
| H | 打印帮助 |

## 典型工作流

1. 用文本编辑器打开 `config.ini`，填入你的 PCB 尺寸、安装孔、侧面开孔位置（单位 mm）。
2. 运行 `./run.sh`，按 **F5** 重建，检查外壳是否包住板子、开孔位置对不对。
3. 满意后按 **S** 导出 `case_output.stl`，扔进切片软件（Cura / PrusaSlicer）直接打印。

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

# 安装孔（相对板中心的 x, z, 孔径）
hole = -22, -12, 3.2
hole =  22, -12, 3.2

# 侧壁开孔：面, u中心, 宽度, 底高, 高度
# 面: 0=前(+z) 1=后(-z) 2=左(-x) 3=右(+x)
# u: front/back 用 x 坐标，left/right 用 z 坐标
cutout = 0, -15, 12, 4, 7   # 前面 USB 口
```

坐标系：板子中心为原点，X 向右、Z 向前、Y 向上。所有尺寸单位 mm，导出的 STL 无需缩放。

## 形状预设

配置文件用 `shape` 字段切换形状（默认 `box`）：

| shape | 含义 | 示例配置 |
|---|---|---|
| `box`（默认） | 矩形 PCB 外壳 | `config.ini` |
| `sphere` | 球体 | `config_sphere.ini` |
| `ellipsoid` | 椭球体 | `config_ellipsoid.ini` |
| `keycap` | 键盘按钮（四棱台） | `config_keycap.ini` |
| `plate` | 带矩形开孔的平板 | `config_laptop_a/b/c/d.ini` |

完整参数说明、笔记本四面示例和常见问题见 **TUTORIAL.md**。
项目状态、未完成功能清单与交接说明见 **PROJECT_STATUS.md**（新会话接手前请先读）。

## 实现要点

- **分段墙算法**：侧壁开孔不用 CSG 布尔运算，而是把墙面按开孔边界切成多个矩形段，
  每段生成一个盒子。稳定、不依赖外部几何库，代价是有少量内部重叠面（切片软件会自动处理）。
- **索引网格**：统一的顶点/法线 + 三角形索引结构；STL 加载时展开为独立顶点，OBJ 支持索引与多边形三角化。
- **STL 自动识别**：按文件大小判定二进制 STL（`84 + 50×N`），否则按 ASCII 解析。
- **安装柱**：带中心螺丝孔的圆环柱，位置与 PCB 安装孔一一对应。

## 已知限制

- 开孔目前只支持矩形，且必须完全位于墙面范围内（自动裁剪）。
- 圆柱/圆环柱是固定形状，暂不支持异形安装柱。
- `keycap` 为四棱台近似，不支持圆角键帽和碗形顶面；`plate` 开孔仅支持矩形。
- STL 查看器只做显示，不编辑导入的网格。
- 使用 Mesa llvmpipe 软件渲染，超大网格（百万三角形级）会慢；日常 PCB 场景（几百到几千三角形）流畅。

## 文件结构

```
main.cpp          渲染循环、轨道相机、交互、快捷键
mesh.h/cpp        网格数据结构、STL/OBJ 读写、基本几何体
case_builder.h/cpp 配置解析、外壳与多种形状生成
math3d.h          Vec3 / Mat4（复用自黑洞项目）
config.ini        默认配置（矩形 PCB 外壳）
config_*.ini      球体/椭球/键帽/笔记本四面示例
TUTORIAL.md       配置预设与建模教程
```
