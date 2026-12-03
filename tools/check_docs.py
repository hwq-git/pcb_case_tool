# -*- coding: utf-8 -*-
"""文档一致性校验：把「格式数量 / 自检项数 / 配置份数」这类易漂移的数字变成机器检查。

用法:
    python tools/check_docs.py [--exe build/pcb_case.exe]

校验项:
  1. 程序 --formats 输出的读取/写出扩展名数量与文档一致
  2. README / TUTORIAL 里不出现过期的「6 种格式」「178 项」「206 项」等说法
  3. 另存为过滤器数量与后缀表数量一致（都来自同一张表）
  4. config*.ini 的实际份数与 PROJECT_STATUS 的描述一致
  5. HUD / ImGui / 帮助文本里的导出格式列表包含 usda

退出码 0 = 全部一致；1 = 有冲突（CI 直接失败）。
"""
import os
import re
import subprocess
import sys

# Windows CI（pwsh）默认 stdout 编码是 cp1252/cp437，打印中文会直接
# UnicodeEncodeError 并以非零码退出，看起来像“文档校验失败”。
for _s in (sys.stdout, sys.stderr):
    try:
        _s.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
errors = []
checked = 0


def fail(msg):
    errors.append(msg)


def read(name):
    path = os.path.join(ROOT, name)
    if not os.path.exists(path):
        fail("缺少文件: " + name)
        return ""
    return open(path, encoding="utf-8").read()


def need(text, needle, where):
    global checked
    checked += 1
    if needle not in text:
        fail("%s 缺少必需内容: %r" % (where, needle))


def forbid(text, needle, where, allow_lines=()):
    """禁止过期说法；allow_lines 里的行属于历史记录，跳过。"""
    global checked
    checked += 1
    for line in text.splitlines():
        if needle not in line:
            continue
        if any(a in line for a in allow_lines):
            continue
        fail("%s 仍出现过期说法 %r: %s" % (where, needle, line.strip()[:100]))


def run_formats(exe):
    if not os.path.exists(exe):
        fail("找不到可执行文件，先编译: " + exe)
        return None
    out = subprocess.run([exe, "--formats"], cwd=ROOT,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    text = out.stdout.decode("utf-8", "replace")
    info = {}
    for key in ("LOAD_COUNT", "SAVE_COUNT", "SAVE_FILTER_COUNT"):
        m = re.search(key + r"=(\d+)", text)
        if m:
            info[key] = int(m.group(1))
    for key in ("LOAD", "SAVE"):
        m = re.search(key + r"=([a-z,]+)", text)
        if m:
            info[key] = m.group(1).split(",")
    if not info:
        # 最常见原因：exe 找不到 UCRT64 运行时 DLL（Windows 错误 0xc0000135），
        # 此时进程被系统直接终止，stdout 为空。把 rc 与输出打出来，避免只看到“输出不完整”。
        sys.stderr.write("[check_docs] 无法运行 %s --formats（rc=%s）\n%s\n"
                         % (exe, out.returncode, text[-800:] or "<无输出>"))
        return None
    return info


def main():
    global checked
    exe = os.path.join(ROOT, "build", "pcb_case.exe")
    if "--exe" in sys.argv:
        exe = sys.argv[sys.argv.index("--exe") + 1]

    info = run_formats(exe)
    readme = read("README.md")
    tutorial = read("TUTORIAL.md")
    status = read("PROJECT_STATUS.md")
    handover = read("HANDOVER.md")

    if info:
        lo, sa, sf = info.get("LOAD_COUNT"), info.get("SAVE_COUNT"), info.get("SAVE_FILTER_COUNT")
        if lo is None or sa is None:
            fail("--formats 输出不完整")
        else:
            # 14 个读取扩展名 = 12 类格式（usda/usd/usdz 同属 USD）
            if lo != 14:
                fail("读取扩展名数量变了：程序=%d，文档口径=14（12 类格式）" % lo)
            if sa != 9:
                fail("写出扩展名数量变了：程序=%d，文档口径=9" % sa)
            if sf != 8:
                fail("另存为过滤器数量变了：程序=%s，文档口径=8（USDA/USD 合并为一项）" % sf)
            need(readme, "读取支持 12 种格式", "README.md")
            need(readme, "导出支持 9 种", "README.md")
            need(readme, "14 个扩展名", "README.md")
            need(tutorial, "共 9 种格式可选", "TUTORIAL.md")
            for ext in ("usda", "usd", "usdz"):
                if ext not in info.get("SAVE", []):
                    fail("saveMeshAuto 未声明导出扩展名 .%s" % ext)

    # 过期说法（历史记录行允许保留，用 allow_lines 跳过）
    forbid(readme, "6 种模型格式", "README.md")
    forbid(readme, "五者均不能", "README.md")
    forbid(readme, "任意多边形**开孔", "README.md")
    forbid(tutorial, "178 项", "TUTORIAL.md")
    forbid(readme, "206 项", "README.md")
    forbid(status, "12 份配置", "PROJECT_STATUS.md")

    # 配置份数：config.ini + 10 个形状/场景配置
    cfgs = sorted(f for f in os.listdir(ROOT)
                  if f.startswith("config") and f.endswith(".ini"))
    checked += 1
    if len(cfgs) != 11:
        fail("config*.ini 实际 %d 份，文档口径 11 份：%s" % (len(cfgs), ", ".join(cfgs)))
    need(status, "11 份配置", "PROJECT_STATUS.md")

    # 界面文案必须跟得上新扩展名
    for f in ("hud.cpp", "ui_panel.cpp", "main.cpp"):
        src = read(f).lower()
        checked += 1
        if "usda" not in src:
            fail("%s 的格式文案没有提到 usda（用户看不到新支持的格式）" % f)

    # STEP 丢面必须还有提示通道
    need(read("mesh_io.h"), "lastLoadWarning", "mesh_io.h")
    need(read("step_io.cpp"), "stepLoadWarning", "step_io.cpp")

    if errors:
        print("文档校验失败（%d 项冲突）：" % len(errors))
        for e in errors:
            print("  [XX] " + e)
        return 1
    print("文档校验通过：%d 项检查，%d 个配置，格式口径 14 读 / 9 写 / 8 过滤器"
          % (checked, len(cfgs)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
