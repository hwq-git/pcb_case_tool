#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
PCB Case Tool 一键发布脚本
==========================

把「手工复制 DLL → 手写 README.txt → 手工打包 zip → 手工创建 GitHub Release 上传」
整条流程自动化，一条命令搞定。

用法
----
    python tools/release.py v1.0.3                 # 打包 + 创建 Release 并上传
    python tools/release.py v1.0.3 --dry-run       # 只打包、不创建 Release / 不上传
    python tools/release.py v1.0.3 --no-build      # 跳过编译，直接用现有 pcb_case.exe
    python tools/release.py v1.0.3 --no-push       # 不推送代码（默认会先 push 未提交/未推送的改动）

它会：
1. （可选）跑 ./build_mingw.sh 编译 + 244 项自检，拿到最新 pcb_case.exe
2. 用 objdump 递归扫描 pcb_case.exe 的 DLL 依赖闭包，自动区分：
   - MSYS2 运行时 DLL（libgcc / libstdc++ / libwinpthread / glew / glfw / zlib ...）→ 打包
   - 系统 DLL（KERNEL32 / USER32 / GDI32 / SHELL32 / comdlg32 / api-ms-win-* / 大写 OPENGL32）→ 跳过
3. 生成两个发布目录（GPU 版不附 Mesa opengl32.dll，Software 版附 Mesa + 全依赖链）
4. 自动写 README.txt（含版本号、自检项数、本版说明）
5. 用 Python zipfile 打 zip（软件版用 ZIP_STORED 避免 56MB 重压耗时）
6. 通过 GitHub REST API 创建 Release 并上传两个 zip（凭据来自 Git Credential Manager）
7. 打印 Release 链接

依赖：MSYS2 UCRT64（objdump / 运行时 DLL）、Python 3、Git Credential Manager。
"""

import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import zipfile
import json
import urllib.request
import urllib.error

PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
UCRT64_BIN = r"C:\msys64\ucrt64\bin"
OBJDUMP = os.path.join(UCRT64_BIN, "objdump.exe")

REPO = "hwq-git/pcb_case_tool"
API_BASE = "https://api.github.com"
UPLOAD_BASE = "https://uploads.github.com"

# 系统 DLL：递归扫描时跳过（不打包）。小写形式可能在 MSYS2 bin 里也有同名文件，
# 这里只保留「真正的系统 DLL」。注意 opengl32.dll 的 Mesa 版在 MSYS2 bin 里，
# 所以不能把小写 opengl32 放进系统名单——它需要单独按 GPU/Software 区分。
SYSTEM_DLLS = {
    "KERNEL32.dll", "USER32.dll", "GDI32.dll", "SHELL32.dll",
    "comdlg32.dll", "comctl32.dll", "ole32.dll", "oleaut32.dll",
    "VERSION.dll", "ADVAPI32.dll", "IMM32.dll", "WINMM.dll",
    "WS2_32.dll", "WINSPOOL.DRV", "SHLWAPI.dll", "RPCRT4.dll",
    "OPENGL32.dll",  # 系统 OpenGL（大写），GPU 版用这个
    "msvcrt.dll", "ntdll.dll", "CRYPT32.dll", "bcrypt.dll",
    "d3d11.dll", "dxgi.dll", "gdi32full.dll",
}

def system_dll(name: str) -> bool:
    """判断一个 DLL 名是否为系统 DLL（不打包）。"""
    up = name.upper()
    if name in SYSTEM_DLLS:
        return True
    if up in SYSTEM_DLLS:
        return True
    if up.startswith("API-MS-WIN-"):
        return True
    if up.startswith("EXT-MS-WIN-"):
        return True
    # 纯数字开头的系统 DLL（如 api-ms-* 已覆盖），其余保守处理
    return False


def run(cmd, cwd=None, check=True):
    """跑一个命令，返回 (stdout, returncode)。"""
    p = subprocess.run(cmd, cwd=cwd or PROJECT_ROOT,
                       shell=True, text=True,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if check and p.returncode != 0:
        print("[ERROR] 命令失败：%s" % cmd, file=sys.stderr)
        print(p.stdout, file=sys.stderr)
        sys.exit(1)
    return p.stdout, p.returncode


def imports_of(path: str):
    """用 objdump -p 提取一个 PE 文件的 DLL Name 列表。"""
    if not os.path.exists(path):
        return []
    out, rc = run('"%s" -p "%s"' % (OBJDUMP, path), check=False)
    if rc != 0:
        return []
    names = []
    for line in out.splitlines():
        m = re.search(r"DLL Name:\s*(\S+)", line)
        if m:
            names.append(m.group(1))
    return names


def resolve_dll_closure(start_exe: str, include_mesa_opengl: bool):
    """
    从 start_exe 递归扫描 DLL 依赖闭包。

    返回 (打包的 dll 绝对路径列表, 被跳过但值得一提的项)。
    include_mesa_opengl=True 时，把 MSYS2 里的 Mesa opengl32.dll 也纳入并递归其依赖；
    否则跳过 opengl32.dll（GPU 版用系统 OpenGL）。
    """
    found = {}          # dll 小写名 -> 绝对路径
    visited = set()     # 已扫描过依赖的 dll 名（避免重复递归）

    def add_dll(name: str):
        # name 是 import 表里的 DLL 名，可能大小写不精确
        if system_dll(name):
            return
        # 特判：opengl32.dll 按 GPU/Software 决定
        if name.lower() == "opengl32.dll" and not include_mesa_opengl:
            return
        src = os.path.join(UCRT64_BIN, name)
        if not os.path.exists(src):
            # 大小写不敏感重试
            low = name.lower()
            for f in os.listdir(UCRT64_BIN):
                if f.lower() == low:
                    src = os.path.join(UCRT64_BIN, f)
                    break
        if not os.path.exists(src):
            print("[warn] 找不到 DLL（跳过）：%s" % name)
            return
        found[name.lower()] = src

    def scan(path: str):
        for name in imports_of(path):
            if system_dll(name):
                continue
            if name.lower() == "opengl32.dll" and not include_mesa_opengl:
                continue
            add_dll(name)
            key = name.lower()
            if key in found and key not in visited:
                visited.add(key)
                scan(found[key])

    scan(start_exe)
    # 处理已发现但还没扫依赖的
    changed = True
    while changed:
        changed = False
        for key, path in list(found.items()):
            if key not in visited:
                visited.add(key)
                scan(path)
                changed = True

    return [found[k] for k in sorted(found)]


def selfcheck_count():
    """从 selftest.cpp 读自检项数（避免手填数字漂移）。"""
    selftest = os.path.join(PROJECT_ROOT, "selftest.cpp")
    if not os.path.exists(selftest):
        return None
    txt = open(selftest, encoding="utf-8", errors="ignore").read()
    # 找一个可靠数字：统计 [PASS]/[FAIL] 之外，读文件里 "项" 附近的数字不可靠，
    # 改为直接运行 selftest.exe 抓 "通过" 数字。
    return None


def run_selftest_count():
    """运行 build/selftest.exe，抓「N 通过」里的 N。"""
    exe = os.path.join(PROJECT_ROOT, "build", "selftest.exe")
    if not os.path.exists(exe):
        return None
    out, rc = run('"%s"' % exe, check=False)
    m = re.search(r"(\d+)\s*通过", out)
    if m:
        return int(m.group(1))
    return None


def write_readme(flavor: str, version: str, notes: str, count) -> str:
    """写发布包里的 README.txt，返回内容。"""
    if flavor == "gpu":
        title = "PCB Case Tool - 硬件加速版（系统 OpenGL 3.3 Core） %s" % version
        intro = "使用系统 OpenGL 驱动，需 OpenGL 3.3 Core（独显 / 新核显）。"
        run_cmd = "双击 run_gpu.bat；或在 MSYS2 终端执行 ./run.sh。"
        deps = (
            "pcb_case.exe、glew32.dll / glfw3.dll / zlib1.dll、\n"
            "MinGW C++ 运行时 libgcc_s_seh-1.dll / libstdc++-6.dll / libwinpthread-1.dll。\n"
            "不附 Mesa opengl32.dll，使用系统 OpenGL。"
        )
    elif flavor == "lite":
        title = "PCB Case Tool - 极简版（软件渲染 + 无 ImGui 面板） %s" % version
        intro = "面向最老的产线机器：软件渲染兜底 + 去掉 ImGui 参数面板，体积与内存占用最小。"
        run_cmd = "双击 run_software.bat；或在 MSYS2 终端执行 ./run.sh。"
        deps = (
            "pcb_case.exe（已关 ImGui 面板）、glew32.dll / glfw3.dll / zlib1.dll、\n"
            "MinGW C++ 运行时、Mesa opengl32.dll 及其全依赖链，\n"
            "无需安装 MSYS2。参数面板不可用（I 键无效果），ini + 快捷键方案照常。"
        )
    else:
        title = "PCB Case Tool - 软件渲染版（Mesa llvmpipe） %s" % version
        intro = "内置 Mesa llvmpipe 全依赖链，无独显 / 远程桌面 / 老机器可用。"
        run_cmd = "双击 run_software.bat；或在 MSYS2 终端执行 ./run.sh。"
        deps = (
            "pcb_case.exe、glew32.dll / glfw3.dll / zlib1.dll、\n"
            "MinGW C++ 运行时、Mesa opengl32.dll 及其全依赖链（libgallium_wgl / libLLVM / libz 等），\n"
            "无需安装 MSYS2。"
        )
    cnt = "（%d 项自检通过）" % count if count else ""
    lines = [
        "# %s" % title,
        "",
        intro,
        "",
        "## 运行",
        "- Windows：%s" % run_cmd,
        "- 不建议直接双击 pcb_case.exe：可能选中错误的 OpenGL 后端导致黑屏。",
        "",
        "## 完整性校验（可选）",
        "- 下载或拷贝后如怀疑文件不全/损坏，双击 `check.bat`（Windows）或执行 `./check.sh`（Linux/macOS）。",
        "- 校验通过会显示 ALL OK；失败会列出缺失/损坏的文件，请重新下载或重新拷贝。",
        "",
        "## 依赖（已全部随包提供，无需安装 MSYS2）",
        "- %s" % deps,
        "- config.ini、demo_model.glb、step_brep_m3.step（M3 螺母回归夹具）",
        "",
        "## 本版%s" % cnt,
    ]
    if notes:
        lines += [l for l in notes.splitlines()]
    else:
        lines.append("- （本版说明见 CHANGELOG.md）")
    lines += [
        "",
        "## 快捷键（常用）",
        "O 打开 / F5 重建 / S/E 导出 / Ctrl+S 另存为 / C 颜色 / I ImGui / L 切片 / P G-code / H 帮助。",
        "",
    ]
    return "\n".join(lines) + "\n"


def build_release_dir(flavor: str, version: str, notes: str, count) -> str:
    """生成发布目录，返回目录路径。flavor: gpu / software / lite。"""
    out = os.path.join(PROJECT_ROOT, "release", "pcb_case_tool_%s_%s" % (flavor, version))
    if os.path.exists(out):
        shutil.rmtree(out)
    os.makedirs(out)

    # 1) exe（lite 版用精简编译产物）
    if flavor == "lite":
        exe_src = os.path.join(PROJECT_ROOT, "pcb_case_lite.exe")
    else:
        exe_src = os.path.join(PROJECT_ROOT, "pcb_case.exe")
    if not os.path.exists(exe_src):
        print("[ERROR] 找不到 %s，请先编译（去掉 --no-build / --lite）。" % os.path.basename(exe_src), file=sys.stderr)
        sys.exit(1)
    shutil.copy(exe_src, os.path.join(out, "pcb_case.exe"))

    # 2) DLL 闭包（lite 走软件渲染，附 Mesa）
    include_mesa = (flavor in ("software", "lite"))
    dlls = resolve_dll_closure(exe_src, include_mesa)
    for d in dlls:
        shutil.copy(d, os.path.join(out, os.path.basename(d)))

    # 3) 配置文件与示例
    for f in ["config.ini", "demo_model.glb", "step_brep_m3.step", "imgui.ini"]:
        src = os.path.join(PROJECT_ROOT, f)
        if os.path.exists(src):
            shutil.copy(src, os.path.join(out, f))

    # 4) 启动脚本
    if flavor == "gpu":
        shutil.copy(os.path.join(PROJECT_ROOT, "release", "_tpl_run_gpu.sh"),
                    os.path.join(out, "run.sh"))
        shutil.copy(os.path.join(PROJECT_ROOT, "release", "_tpl_run_gpu.bat"),
                    os.path.join(out, "run_gpu.bat"))
    else:
        shutil.copy(os.path.join(PROJECT_ROOT, "release", "_tpl_run_software.sh"),
                    os.path.join(out, "run.sh"))
        shutil.copy(os.path.join(PROJECT_ROOT, "release", "_tpl_run_software.bat"),
                    os.path.join(out, "run_software.bat"))
    # 诊断脚本（所有版都有）
    shutil.copy(os.path.join(PROJECT_ROOT, "release", "_tpl_diag.bat"),
                os.path.join(out, "diag.bat"))
    shutil.copy(os.path.join(PROJECT_ROOT, "release", "_tpl_diag.sh"),
                os.path.join(out, "diag.sh"))

    # 5) 完整性校验三件套（hashes.sha256 + check.bat + check.sh）
    write_checksums(out)

    # 6) README.txt
    with open(os.path.join(out, "README.txt"), "w", encoding="utf-8") as f:
        f.write(write_readme(flavor, version, notes, count))

    return out


# 校验相关文件本身不参与哈希（否则自指）。这些名字在 hashes.sha256 里被排除。
_CHECKSUM_SKIP = {"hashes.sha256", "check.bat", "check.sh"}


def sha256_of(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def write_checksums(out_dir: str) -> None:
    """
    在发布目录里生成完整性校验三件套：
      - hashes.sha256   每个文件的 SHA256 清单（格式兼容 `sha256sum -c`）
      - check.bat       Windows 双击校验（用系统自带 certutil，零依赖）
      - check.sh        Linux/macOS 校验（用 sha256sum / shasum）

    hashes.sha256 与 check.* 本身不参与校验。
    """
    files = []
    for root, _, names in os.walk(out_dir):
        for n in sorted(names):
            if n in _CHECKSUM_SKIP:
                continue
            full = os.path.join(root, n)
            rel = os.path.relpath(full, out_dir).replace("\\", "/")
            files.append((rel, full))

    # 1) hashes.sha256
    lines = ["# PCB Case Tool 完整性校验清单", "# 用法：sha256sum -c hashes.sha256（Linux）或双击 check.bat（Windows）"]
    for rel, full in files:
        lines.append("%s  %s" % (sha256_of(full), rel))
    with open(os.path.join(out_dir, "hashes.sha256"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")

    # 2) check.bat（Windows：certutil -hashfile，逐行读 hashes.sha256）
    # 注意：
    #   - bat 文件用 CRLF，且避免中文（老终端代码页 cp936/cp437 下中文会乱码或报错）。
    #   - certutil 输出是本地化的（中文系统是「SHA256 的 xxx 哈希:」），不能靠匹配
    #     「SHA256」或标题行；这里用 findstr 只保留 64 位十六进制那一行，语言无关。
    bat_lines = [
        "@echo off",
        "setlocal enabledelayedexpansion",
        "set ERR=0",
        "if not exist hashes.sha256 (",
        "  echo [ERROR] hashes.sha256 not found.",
        "  exit /b 1",
        ")",
        "echo ============================================",
        "echo  PCB Case Tool - integrity check",
        "echo ============================================",
        "for /f \"usebackq tokens=1,2\" %%a in (\"hashes.sha256\") do (",
        "  set _expect=%%a",
        "  set _file=%%b",
        "  set _line=%%a",
        "  if not \"!_line:~0,1!\"==\"#\" if not \"%%a\"==\"\" (",
        "    set _actual=",
        "    if exist \"!_file!\" (",
        "      for /f \"delims=\" %%h in ('certutil -hashfile \"!_file!\" SHA256 2^>nul ^| findstr /r \"^[0-9a-fA-F][0-9a-fA-F]*$\"') do set _actual=%%h",
        "      if /i \"!_actual!\"==\"!_expect!\" (",
        "        echo  [OK]   !_file!",
        "      ) else (",
        "        echo  [FAIL] !_file!",
        "        echo         expected !_expect!",
        "        echo         actual   !_actual!",
        "        set ERR=1",
        "      )",
        "    ) else (",
        "      echo  [MISS] !_file!",
        "      set ERR=1",
        "    )",
        "  )",
        ")",
        "echo ============================================",
        "if \"!ERR!\"==\"1\" (",
        "  echo  RESULT: FAILED - files missing or corrupted.",
        "  echo  Please re-download or re-copy the package.",
        "  pause",
        "  exit /b 1",
        ") else (",
        "  echo  RESULT: ALL OK.",
        "  pause",
        "  exit /b 0",
        ")",
    ]
    with open(os.path.join(out_dir, "check.bat"), "w", encoding="utf-8", newline="\r\n") as f:
        f.write("\r\n".join(bat_lines) + "\r\n")

    # 3) check.sh（Linux/macOS：优先 sha256sum，退化到 shasum）
    sh_lines = [
        "#!/usr/bin/env sh",
        "# PCB Case Tool 完整性校验",
        "set -e",
        'cd "$(dirname "$0")"',
        'if command -v sha256sum >/dev/null 2>&1; then',
        '  sha256sum -c hashes.sha256',
        'elif command -v shasum >/dev/null 2>&1; then',
        '  shasum -a 256 -c hashes.sha256',
        'else',
        '  echo "[ERROR] no sha256sum / shasum found."',
        '  exit 1',
        'fi',
        'echo "RESULT: ALL OK."',
    ]
    with open(os.path.join(out_dir, "check.sh"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(sh_lines) + "\n")
    os.chmod(os.path.join(out_dir, "check.sh"), 0o755)


def zip_dir(src_dir: str, zip_path: str, stored: bool):
    """把 src_dir 的内容打成 zip（不含顶层目录名）。"""
    if os.path.exists(zip_path):
        os.remove(zip_path)
    comp = zipfile.ZIP_STORED if stored else zipfile.ZIP_DEFLATED
    with zipfile.ZipFile(zip_path, "w", comp) as z:
        base = os.path.basename(src_dir.rstrip(os.sep))
        for root, _, files in os.walk(src_dir):
            for f in files:
                full = os.path.join(root, f)
                rel = os.path.relpath(full, src_dir)
                # zip 内带一层目录名（跟历史 v1.0.x 包一致）
                z.write(full, os.path.join(base, rel))
    return zip_path


def github_token():
    """从 Git Credential Manager 拿 github.com 的 token。"""
    p = subprocess.run(
        ["git", "credential", "fill"],
        input="protocol=https\nhost=github.com\n\n",
        text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        cwd=PROJECT_ROOT)
    if p.returncode != 0:
        return None
    m = re.search(r"password=(\S+)", p.stdout)
    return m.group(1) if m else None


def api_request(method: str, url: str, token: str, data=None, headers_extra=None):
    """发一个 GitHub API 请求，返回 (status, json-or-None)。"""
    req = urllib.request.Request(url, method=method)
    req.add_header("Authorization", "Bearer %s" % token)
    req.add_header("Accept", "application/vnd.github+json")
    req.add_header("X-GitHub-Api-Version", "2022-11-28")
    req.add_header("User-Agent", "pcb_case_tool-release")
    if headers_extra:
        for k, v in headers_extra.items():
            req.add_header(k, v)
    body = None
    if data is not None:
        body = json.dumps(data).encode("utf-8")
        req.add_header("Content-Type", "application/json")
    try:
        resp = urllib.request.urlopen(req, data=body, timeout=120)
        raw = resp.read().decode("utf-8")
        return resp.status, (json.loads(raw) if raw else None)
    except urllib.error.HTTPError as e:
        raw = e.read().decode("utf-8", errors="replace")
        try:
            return e.code, json.loads(raw)
        except Exception:
            return e.code, {"message": raw}
    except Exception as e:
        return None, {"message": str(e)}


def upload_asset(token: str, release_id: int, filepath: str, name: str):
    """上传一个 zip 到指定 Release。"""
    url = "%s/repos/%s/releases/%d/assets?name=%s" % (UPLOAD_BASE, REPO, release_id, name)
    with open(filepath, "rb") as f:
        data = f.read()
    req = urllib.request.Request(url, data=data, method="POST")
    req.add_header("Authorization", "Bearer %s" % token)
    req.add_header("Accept", "application/vnd.github+json")
    req.add_header("User-Agent", "pcb_case_tool-release")
    req.add_header("Content-Type", "application/octet-stream")
    try:
        resp = urllib.request.urlopen(req, timeout=600)
        return resp.status, resp.read().decode("utf-8", errors="replace")
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode("utf-8", errors="replace")


def ensure_templates():
    """生成启动脚本模板（幂等）。"""
    tpl_dir = os.path.join(PROJECT_ROOT, "release")
    os.makedirs(tpl_dir, exist_ok=True)
    templates = {
        "_tpl_run_gpu.sh": "#!/usr/bin/env bash\n"
                           "# 硬件加速版：使用系统 OpenGL 驱动，需 OpenGL 3.3 Core。\n"
                           "set -e\n"
                           'cd "$(dirname "$0")"\n'
                           "unset GALLIUM_DRIVER\n"
                           './pcb_case.exe "$@"\n',
        "_tpl_run_software.sh": "#!/usr/bin/env bash\n"
                                "# 软件渲染版：随包 Mesa llvmpipe，无需 MSYS2 / 独显。\n"
                                "set -e\n"
                                'cd "$(dirname "$0")"\n'
                                "export GALLIUM_DRIVER=llvmpipe\n"
                                './pcb_case.exe "$@"\n',
        "_tpl_run_gpu.bat": "@echo off\r\n"
                            "set GALLIUM_DRIVER=\r\n"
                            "pcb_case.exe %*\r\n"
                            "if errorlevel 1 (\r\n"
                            "  echo.\r\n"
                            "  echo [提示] 启动失败：本机可能不支持 OpenGL 3.3 Core（独显缺失或驱动过旧）。\r\n"
                            "  echo        请双击 diag.bat 诊断，或改用「软件渲染版」包。\r\n"
                            "  pause\r\n"
                            ")\r\n",
        "_tpl_run_software.bat": "@echo off\r\n"
                                 "set GALLIUM_DRIVER=llvmpipe\r\n"
                                 "pcb_case.exe %*\r\n",
        "_tpl_diag.bat": "@echo off\r\n"
                         "echo ============================================\r\n"
                         "echo  PCB Case Tool - OpenGL diagnostics\r\n"
                         "echo ============================================\r\n"
                         "pcb_case.exe --diag\r\n"
                         "echo.\r\n"
                         "echo  See DIAG_ADVICE above for which package to use.\r\n"
                         "pause\r\n",
        "_tpl_diag.sh": "#!/usr/bin/env bash\n"
                        "set -e\n"
                        'cd "$(dirname "$0")"\n'
                        './pcb_case.exe --diag\n',
    }
    for name, content in templates.items():
        p = os.path.join(tpl_dir, name)
        if not os.path.exists(p):
            with open(p, "w", newline="\n") as f:
                f.write(content)


def build_lite():
    """编译无 ImGui 的精简版 exe（pcb_case_lite.exe），用于产线老机器最小包。

    用独立 build 目录避免污染主 build；编译后把 exe 复制到项目根目录。
    """
    print("[lite] 编译精简版（-DPCB_ENABLE_IMGUI=OFF）...")
    run('cmake -S . -B build_lite -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DPCB_ENABLE_IMGUI=OFF')
    run("cmake --build build_lite -j4")
    src = os.path.join(PROJECT_ROOT, "build_lite", "pcb_case.exe")
    if not os.path.exists(src):
        print("[ERROR] 精简版编译失败：找不到 build_lite/pcb_case.exe", file=sys.stderr)
        sys.exit(1)
    dst = os.path.join(PROJECT_ROOT, "pcb_case_lite.exe")
    shutil.copy(src, dst)
    print("[lite] 已生成 pcb_case_lite.exe")


def push_code():
    """推送本地未推送的改动到 origin/main（用 openssl 后端绕开 schannel TLS 问题）。"""
    out, rc = run("git status --porcelain", check=False)
    dirty = out.strip() != ""
    if dirty:
        print("[push] 有未提交改动，先提交：")
        run('git add -A')
        run('git commit -m "chore: 发布前自动提交"')
    # 检查是否领先 origin
    _, rc = run("git rev-list --count origin/main..main", check=False)
    # 直接 push（用 openssl 后端）
    token = github_token()
    if not token:
        print("[warn] 拿不到 GitHub token，跳过 push，仅本地打包。")
        return
    url = "https://%s@github.com/%s.git" % (token, REPO)
    out, rc = run('git -c http.version=HTTP/1.1 -c http.sslBackend=openssl push "%s" main' % url,
                  check=False)
    if rc != 0:
        print("[warn] push 失败（可能已是最新，或网络问题）：")
        print(out)
    else:
        print("[push] 已推送 origin/main")


def main():
    ap = argparse.ArgumentParser(description="PCB Case Tool 一键发布")
    ap.add_argument("version", help="版本号，如 v1.0.3")
    ap.add_argument("--dry-run", action="store_true", help="只打包，不创建/上传 Release")
    ap.add_argument("--no-build", action="store_true", help="跳过编译，直接用现有 pcb_case.exe")
    ap.add_argument("--no-push", action="store_true", help="不推送代码")
    ap.add_argument("--lite", action="store_true", help="额外产出极简版包（关 ImGui，软件渲染）")
    ap.add_argument("--notes", help="本版说明（多行文本），默认从 CHANGELOG 顶部取")
    args = ap.parse_args()

    version = args.version
    if not re.match(r"^v\d+\.\d+\.\d+$", version):
        print("[ERROR] 版本号格式应为 vX.Y.Z，如 v1.0.3", file=sys.stderr)
        sys.exit(1)

    os.chdir(PROJECT_ROOT)
    ensure_templates()

    # 1) 编译
    if not args.no_build:
        print("=== 1/5 编译 + 自检 ===")
        run("./build_mingw.sh")
    if args.lite:
        # 极简版：额外编译一个关 ImGui 的精简 exe
        build_lite()

    # 2) 自检项数
    count = run_selftest_count()
    print("=== 2/5 自检项数：%s ===" % (count if count else "未知"))

    # 3) 本版说明
    notes = args.notes
    if notes is None:
        changelog = os.path.join(PROJECT_ROOT, "CHANGELOG.md")
        if os.path.exists(changelog):
            txt = open(changelog, encoding="utf-8").read()
            m = re.search(r"##\s*本轮[：:]([^\n]*)\n(.*?)(?=\n##\s|\Z)", txt, re.S)
            if m:
                notes = m.group(0)
        if notes is None:
            notes = ""

    # 4) 打包
    print("=== 3/5 打包 GPU / Software%s ===" % (" / Lite" if args.lite else ""))
    gpu_dir = build_release_dir("gpu", version, notes, count)
    sw_dir = build_release_dir("software", version, notes, count)
    gpu_zip = os.path.join(PROJECT_ROOT, "release", "pcb_case_tool_gpu_%s.zip" % version)
    sw_zip = os.path.join(PROJECT_ROOT, "release", "pcb_case_tool_software_%s.zip" % version)
    lite_zip = None
    if args.lite:
        lite_dir = build_release_dir("lite", version, notes, count)
        lite_zip = os.path.join(PROJECT_ROOT, "release", "pcb_case_tool_lite_%s.zip" % version)
    # 都用 DEFLATED（历史 v1.0.2 即如此，libLLVM 152MB 可压到 ~45MB）。
    # software/lite 版较大，压缩耗时较长（约 1~3 分钟），属正常。
    zip_dir(gpu_dir, gpu_zip, stored=False)
    zip_dir(sw_dir, sw_zip, stored=False)
    if lite_zip:
        zip_dir(lite_dir, lite_zip, stored=False)
    print("  GPU zip:       %s (%d KB)" % (gpu_zip, os.path.getsize(gpu_zip) // 1024))
    print("  Software zip:  %s (%d KB)" % (sw_zip, os.path.getsize(sw_zip) // 1024))
    if lite_zip:
        print("  Lite zip:      %s (%d KB)" % (lite_zip, os.path.getsize(lite_zip) // 1024))

    if args.dry_run:
        print("\n[dry-run] 已打包完成，未创建 Release。目录见 release/")
        print("  下次正式发布：python tools/release.py %s%s" % (version, " --lite" if args.lite else ""))
        return

    # 5) 推送 + 创建 Release
    if not args.no_push:
        print("=== 4/5 推送代码 ===")
        push_code()

    token = github_token()
    if not token:
        print("[ERROR] 拿不到 GitHub token（Git Credential Manager 未登录）。", file=sys.stderr)
        sys.exit(1)

    print("=== 5/5 创建 Release 并上传 ===")
    tag = version
    body = "## %s\n\n%s\n\n自动打包（依赖闭包已用 objdump 递归扫描）。\n" % (
        version, notes if notes else "见 CHANGELOG.md")

    # 先查 tag 是否已存在
    status, _ = api_request("GET", "%s/repos/%s/releases/tags/%s" % (API_BASE, REPO, tag), token)
    if status == 200:
        print("[warn] tag %s 已存在，跳过创建，直接尝试上传资产。" % tag)
        status, rel = api_request("GET", "%s/repos/%s/releases/tags/%s" % (API_BASE, REPO, tag), token)
        release_id = rel["id"] if rel else None
    else:
        status, rel = api_request("POST", "%s/repos/%s/releases" % (API_BASE, REPO), token,
                                  {"tag_name": tag, "name": tag, "body": body,
                                   "draft": False, "prerelease": False})
        if status != 201:
            print("[ERROR] 创建 Release 失败：%s" % rel, file=sys.stderr)
            sys.exit(1)
        release_id = rel["id"]
        print("  已创建 Release %s (id=%d)" % (tag, release_id))

    uploads = [(gpu_zip, os.path.basename(gpu_zip)),
               (sw_zip, os.path.basename(sw_zip))]
    if lite_zip:
        uploads.append((lite_zip, os.path.basename(lite_zip)))
    for zip_path, name in uploads:
        print("  上传 %s ..." % name)
        st, resp = upload_asset(token, release_id, zip_path, name)
        if st in (200, 201):
            print("    OK")
        else:
            print("    [warn] 上传失败 (%s): %s" % (st, resp))

    print("\n完成：https://github.com/%s/releases/tag/%s" % (REPO, tag))


if __name__ == "__main__":
    main()
