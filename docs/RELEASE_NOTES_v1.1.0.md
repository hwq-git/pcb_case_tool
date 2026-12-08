# 变更说明 · v1.1.0

> **面向团队同步**：本文档汇总 `v1.0.3 → v1.1.0` 期间的改动，含背景、改动清单、验证结果与影响范围，便于快速对齐。
> 发布日期：2026-12-08　·　仓库：[hwq-git/pcb_case_tool](https://github.com/hwq-git/pcb_case_tool)

---

## 一句话总结

本轮把项目从「Windows 独占」升级为**跨平台（Windows / Linux / macOS）**，同时补齐了**一键发布自动化**——原来手工复制 DLL、手写 README、手工打包、手工上传 Release 的流程，现在一条命令完成；并新增 Linux 的 CI 自动构建与发布。

---

## 一、背景与目标

| 项 | 说明 |
|---|---|
| 上一版本 | v1.0.3（含 B 样条曲面补全、真实 SolidWorks 装配体验证等，244 项自检） |
| 本轮目标 | ① 增加跨平台能力（支持 Linux）；② 发布自动化，告别手工对依赖和复制粘贴 |
| 约束 | 本机为 Windows、无 Linux 环境；追求「尽可能轻量」（不引入 FreeType / GTK 等重型依赖） |

---

## 二、改动清单

### 2.1 跨平台（解除 Windows 锁定）

项目原有 3 处 Windows 硬依赖，全部用 **vendored 单文件库**（零系统依赖）替换：

| 原 Windows 依赖 | 替换方案 | 效果 |
|---|---|---|
| HUD 文字用 GDI（`gdi32`） | **stb_truetype**（单头文件） | 跨平台文字光栅化 |
| 文件对话框用 Win32（`comdlg32`） | **tinyfiledialogs**（单文件 C 库） | 跨平台打开/另存为对话框 |
| 字体路径写死 `C:/Windows/Fonts/simhei.ttf` | **按平台自动探测** | Windows simhei / Linux 文泉驿·Noto / macOS PingFang |

**新增/修改文件**：

| 文件 | 说明 |
|---|---|
| `font_io.h/cpp`（新增） | stb_truetype 文字光栅化 + 系统 CJK 字体探测，跨平台 |
| `hud.cpp`（改） | GDI → stb_truetype，解除 `gdi32` 依赖 |
| `file_dialog.cpp`（改） | Win32 OPENFILENAMEW → tinyfiledialogs，解除 `comdlg32` 依赖 |
| `main.cpp`（改） | 字体路径改为 `findSystemCJKFont()` 探测 |
| `CMakeLists.txt`（改） | `project(... CXX C)` 启用 C 语言；按平台链接 ole32(win) / dl+Threads(linux) |
| `third_party/stb/stb_truetype.h`（新增） | vendored stb_truetype v1.28 |
| `third_party/tinyfiledialogs/`（新增） | vendored tinyfiledialogs |

### 2.2 发布自动化

新增 `tools/release.py`，一条命令完成「编译 → 扫描依赖 → 打包 → 创建 Release → 上传」全流程：

```bash
python tools/release.py v1.1.0              # 编译 + 打包 + 创建 Release 并上传
python tools/release.py v1.1.0 --dry-run    # 只打包，不发布
python tools/release.py v1.1.0 --no-build   # 跳过编译（exe 已最新）
python tools/release.py v1.1.0 --no-push    # 不推送代码
```

**自动化处理的关键点**（正是此前手工易错的痛点）：

1. **自动递归扫描 DLL 依赖闭包**：`objdump -p` 从 exe 逐层追依赖，自动区分 MSYS2 运行时 DLL（打包）与系统 DLL（跳过）。
2. **自动区分 GPU / Software 两版**：GPU 版不附 Mesa `opengl32.dll`，Software 版附 Mesa 全依赖链。
3. **自动写 README.txt**：版本号、自检项数从 selftest 实时读取，不会写死。
4. **自动打 zip**：Software 版用 DEFLATED（152MB libLLVM 压到 ~45MB）。
5. **自动建 Release + 上传**：GitHub REST API，token 从 Git Credential Manager 自动取，无需 `gh` CLI。

> 背景：v1.0.0 曾漏打 3 个 MinGW 运行时 DLL，导致未装 MSYS2 的机器启动失败。此坑已固化为自动扫描。

### 2.3 CI 扩展

- `.github/workflows/ci.yml` 新增 **build-linux** job（ubuntu-latest）：编译 + 无头自检 + no-ImGui 降级构建 + `--formats`。
- `.github/workflows/release.yml`（新增）：推送 tag 时，在 ubuntu-latest 编译并打包 Linux 二进制，自动上传到对应 Release。

### 2.4 发布包完整性校验

每个发布包内置**校验三件套**，用户在下载/拷贝后能自检文件是否完整、是否被篡改：

| 文件 | 说明 |
|---|---|
| `hashes.sha256` | 包内每个文件的 SHA256 清单（格式兼容 `sha256sum -c`） |
| `check.bat` | Windows 双击校验，用系统自带 `certutil`（零依赖，语言无关） |
| `check.sh` | Linux/macOS 校验，用 `sha256sum`/`shasum` |

校验结果：文件损坏 → `[FAIL]`（附期望/实际哈希对比）、文件缺失 → `[MISS]`、全部正常 → `ALL OK`。

> 背景：产线场景常是 U 盘拷贝、多人转发、下载中断，DLL 缺一个就启动黑屏（v1.0.0 即漏打 3 个 MinGW 运行时 DLL 栽的）。校验文件把这类问题在分发环节就拦住。

### 2.5 后端诊断（`--diag`）

新增无头诊断命令，终端用户/产线 IT 跑一下就知道该用哪个包：

```bash
pcb_case.exe --diag      # 或双击包内 diag.bat
```

输出本机 OpenGL 的 `VENDOR / RENDERER / VERSION`，并解析版本号判断是否 ≥3.3 Core，给出 `DIAG_ADVICE`（可用硬件加速版 / 请改用软件渲染版）。每个发布包都内置 `diag.bat`（Windows）/`diag.sh`（Linux）。

### 2.6 只读/还原环境适配

产线常有还原卡、无盘工作站、只读 U 盘。改动：

- 新增 `--outdir <目录>` 参数与环境变量 `PCB_CASE_OUTDIR`：所有默认导出文件名（`case_output` / `model_export` / `slice_output` / `panel_export`）都拼上此前缀，指向可写位置。
- **禁用 `imgui.ini` 自动写盘**：窗口状态无关紧要，且只读目录下写文件会失败；真正的配置是 `config.ini`（F5 热重载），不依赖 imgui.ini。

### 2.7 极简版包（Lite）

`python tools/release.py <版本> --lite` 额外产出**极简版**：关 ImGui 面板 + 软件渲染，面向最老的机器。

- exe 体积 5.4MB → 1.6MB（-71%），省的是 ImGui 源码与面板代码。
- **如实说明**：zip 总体积几乎不变（软渲染的 Mesa `libLLVM` 才是大头，压缩后 ~45MB）；Lite 的真实收益是**内存/启动开销最小**，而非 zip 更小。

---

## 三、验证结果

| 验证项 | 平台 | 结果 |
|---|---|---|
| 244 项无头自检 | Windows | 通过，无回归 |
| no-ImGui 降级构建 | Windows | 通过 |
| GUI 实拍（HUD / ImGui 中文） | Windows | 中文正常，无乱码/方块 |
| `--diag` 诊断 | Windows（llvmpipe） | 正确输出 VENDOR/RENDERER/VERSION，判定 GL33 |
| 文档一致性校验 | Windows | 17 项通过 |
| 编译 + 无头自检 | Linux（ubuntu-latest CI） | 全绿 |

**依赖闭包反向验证**：GPU 版 6 个 DLL、Software 版 18 个 DLL，`objdump` 反向扫描缺失依赖均为 **0**。

---

## 四、发布产物

v1.1.0 Release 按平台与渲染方式拆分：

| 包 | 平台 | 大小（约） | 说明 |
|---|---|---|---|
| `pcb_case_tool_gpu_v1.1.0.zip` | Windows | 2.5 MB | 系统 OpenGL 3.3 Core |
| `pcb_case_tool_software_v1.1.0.zip` | Windows | 55 MB | 内置 Mesa llvmpipe |
| `pcb_case_tool_lite_v1.1.0.zip` | Windows | 55 MB | 极简版：关 ImGui + 软件渲染 |
| `pcb_case_tool_linux_v1.1.0.tar.gz` | Linux x86_64 | — | CI 自动构建 |

---

## 五、影响范围与注意事项

- **对现有用户无破坏性影响**：Windows 功能零回归，快捷键、config.ini、导出格式全部不变。
- **Linux 文件对话框依赖 zenity/kdialog**：系统未装时自动回退到控制台输入路径，功能不崩。
- **中文字体**：改为运行时探测，找不到时回退英文提示（HUD 仍工作）。
- **新增编译依赖**：C 编译器（tinyfiledialogs 为 .c 文件，`project()` 已加 `C`）。

### 踩坑记录（供后续参考）

- **`.c` 文件被 CMake 静默忽略**：原 `project(PCBCaseTool CXX)` 只声明 C++，`tinyfiledialogs.c` 没进编译列表，链接 `ld returned 1` 却无任何 undefined reference 信息（极具迷惑性）。改为 `project(... CXX C)` 解决。
- **stb_truetype v1.28 支持 OTF/CFF**：TTF/OTF/TTC 均可，`stbtt_GetFontOffsetForIndex` 处理 TTC 集合。
- **tinyfiledialogs Linux 用 popen 调 zenity/kdialog**：无需 dlopen。

---

## 六、相关链接

- Release 页面：https://github.com/hwq-git/pcb_case_tool/releases
- 详细状态与全量踩坑表：`PROJECT_STATUS.md`
- 接手入口：`HANDOVER.md`
- 用法教程：`TUTORIAL.md`
