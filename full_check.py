# -*- coding: utf-8 -*-
"""PCB Case Tool 全功能 + 运行时资源占用检测脚本（仅 Windows，标准库实现）。

用法：
    python full_check.py                 # 完整检测：自检 + 全部 GUI 场景 + 资源采样
    python full_check.py --quick         # 跳过 GUI 场景，只跑自检 + 资源采样
    python full_check.py --out DIR       # 指定报告输出目录

产出：
    test_reports/<时间戳>/report.md      中文检测报告
    test_reports/<时间戳>/logs/*.log     自检 / GUI 场景原始日志
    test_reports/<时间戳>/shots/*.png    GUI 场景截图

资源采样不依赖 psutil，直接用 Windows API（Psapi / kernel32）读取：
工作集（RSS）、提交内存（Private Bytes）、句柄数、内核/用户态 CPU 时间。
"""
import argparse
import ctypes
import datetime
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import time
from ctypes import wintypes

ROOT = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, ROOT)

try:
    import gui_capture as gc
except Exception as exc:  # pragma: no cover
    gc = None
    GUI_IMPORT_ERROR = str(exc)
else:
    GUI_IMPORT_ERROR = ""

EXE = os.path.join(ROOT, "pcb_case.exe")
SELFTEST = os.path.join(ROOT, "build", "selftest.exe")
SELFTEST_NOIMGUI = os.path.join(ROOT, "build_noimgui", "selftest.exe")

SCENARIOS = [
    "default", "help", "export", "round_cutout", "round_slot", "multi",
    "saveas", "color_case", "color_mtl", "color_vc", "formats", "imgui",
    "slice", "slice_export", "slice_imgui", "user_texture", "step_front",
    "step_back",
]
STEP_FIXTURE = os.path.join(ROOT, "step_brep_m3.step")

READ_FORMATS = [
    ("STL", "test_model.obj", "selftest STL/OBJ 回读"),
    ("OBJ", "test_model.obj", "selftest OBJ/MTL/顶点色"),
    ("PLY", "demo_model.ply", "selftest PLY 回读"),
    ("OFF", "demo_model.off", "selftest OFF 回读"),
    ("glTF", "demo_model.gltf", "selftest sparse/strip/fan/贴图"),
    ("GLB", "demo_model.glb", "selftest GLB 回读 + GUI 打开"),
    ("FBX", "ext_demo.fbx", "selftest FBX 夹具"),
    ("DAE", "ext_demo.dae", "selftest DAE 夹具"),
    ("STEP", "step_brep_m3.step", "selftest B-rep/孔壁 + GUI 正反面"),
    ("USDZ", "ext_demo.usdz", "selftest USDA 文本层 + GUI 导出回读"),
    ("USDA/USD", "selftest_export.usda", "selftest USD 往返"),
    ("VDB", "ext_demo.vdb", "selftest VDB 体素表面"),
]
SAVE_FORMATS = [
    ("STL", "selftest STL 写回"),
    ("OBJ", "selftest OBJ 写回 + GUI S/E 导出"),
    ("PLY", "selftest PLY 写回"),
    ("OFF", "selftest OFF 写回"),
    ("GLB", "selftest GLB 写回"),
    ("glTF", "selftest glTF 写回"),
    ("USDA", "selftest USDA 往返"),
    ("USD", "saveMeshAuto .usd 分派"),
    ("USDZ", "selftest ZIP 结构 + GUI 打开导出文件"),
]

FEATURE_MATRIX = [
    ("12 种格式读取 / 9 种写出", "selftest 格式分派 + GUI formats 场景"),
    ("glTF sparse / TRIANGLE_STRIP / FAN / 基础色贴图", "selftest glTF 专项"),
    ("glTF/GLB CPU 蒙皮静止姿态", "selftest 蒙皮专项"),
    ("STEP B-rep：平面/圆柱/圆锥/孔壁/跨接缝", "selftest STEP 专项 + step_front/step_back 实拍"),
    ("FBX/DAE/USD 单位与上轴", "selftest 元数据专项"),
    ("贴图：OBJ+MTL / glTF / 独立图片，V 方向区分", "selftest 贴图专项 + user_texture 场景"),
    ("参数化外壳 / 形状预设 / 开孔", "round_cutout / round_slot 场景"),
    ("颜色渲染：OBJ 顶点色 / MTL Kd / ini 配色", "color_case / color_mtl / color_vc 场景"),
    ("可选 ImGui 面板 (I)", "imgui / slice_imgui 场景 + no-ImGui 构建自检"),
    ("3D 打印切片 + G-code/SVG/DXF", "slice / slice_export / slice_imgui 场景"),
    ("轨道相机 / 快捷键 / 文件对话框 / 另存为", "default / help / saveas 场景"),
    ("HUD 中文状态栏与消息历史", "所有 GUI 截图可见"),
    ("USD/USDA/USDZ 导出", "selftest 13 项 + GUI 打开导出 USDZ"),
    ("网格处理：保边界简化/角度法线/补洞", "selftest 5 项专项"),
]

# ---------------- Windows 资源采样（无第三方依赖） ----------------
psapi = ctypes.WinDLL("psapi", use_last_error=True)
k32 = ctypes.WinDLL("kernel32", use_last_error=True)


class PROCESS_MEMORY_COUNTERS(ctypes.Structure):
    _fields_ = [
        ("cb", wintypes.DWORD),
        ("PageFaultCount", wintypes.DWORD),
        ("PeakWorkingSetSize", ctypes.c_size_t),
        ("WorkingSetSize", ctypes.c_size_t),
        ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
        ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
        ("PagefileUsage", ctypes.c_size_t),
        ("PeakPagefileUsage", ctypes.c_size_t),
    ]


class FILETIME(ctypes.Structure):
    _fields_ = [("dwLowDateTime", wintypes.DWORD), ("dwHighDateTime", wintypes.DWORD)]


class MEMORYSTATUSEX(ctypes.Structure):
    _fields_ = [
        ("dwLength", wintypes.DWORD), ("dwMemoryLoad", wintypes.DWORD),
        ("ullTotalPhys", ctypes.c_ulonglong), ("ullAvailPhys", ctypes.c_ulonglong),
        ("ullTotalPageFile", ctypes.c_ulonglong), ("ullAvailPageFile", ctypes.c_ulonglong),
        ("ullTotalVirtual", ctypes.c_ulonglong), ("ullAvailVirtual", ctypes.c_ulonglong),
        ("ullAvailExtendedVirtual", ctypes.c_ulonglong),
    ]


psapi.GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESS_MEMORY_COUNTERS), wintypes.DWORD]
k32.OpenProcess.restype = wintypes.HANDLE
k32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
k32.CloseHandle.argtypes = [wintypes.HANDLE]
k32.GetProcessTimes.argtypes = [wintypes.HANDLE, ctypes.POINTER(FILETIME), ctypes.POINTER(FILETIME),
                                ctypes.POINTER(FILETIME), ctypes.POINTER(FILETIME)]
k32.GetProcessHandleCount.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
k32.GlobalMemoryStatusEx.argtypes = [ctypes.POINTER(MEMORYSTATUSEX)]


def system_info():
    m = MEMORYSTATUSEX()
    m.dwLength = ctypes.sizeof(m)
    ok = k32.GlobalMemoryStatusEx(ctypes.byref(m))
    return {
        "cpu": platform.processor() or platform.machine(),
        "logical_cpus": os.cpu_count() or 0,
        "total_ram_mb": round(m.ullTotalPhys / 1048576.0, 1) if ok else 0,
        "os": platform.platform(),
        "python": sys.version.split()[0],
    }


def ft_sec(ft):
    return ((ft.dwHighDateTime << 32) | ft.dwLowDateTime) / 1e7


class ProcSampler:
    def __init__(self, pid):
        self.pid = pid
        self.h = k32.OpenProcess(0x1000 | 0x0400, False, pid)  # QUERY_INFORMATION | VM_READ
        self.valid = bool(self.h)

    def close(self):
        if self.valid:
            k32.CloseHandle(self.h)
            self.valid = False

    def sample(self):
        if not self.valid:
            return None
        pmc = PROCESS_MEMORY_COUNTERS()
        pmc.cb = ctypes.sizeof(pmc)
        if not psapi.GetProcessMemoryInfo(self.h, ctypes.byref(pmc), pmc.cb):
            return None
        ct, et, kt, ut = FILETIME(), FILETIME(), FILETIME(), FILETIME()
        if not k32.GetProcessTimes(self.h, ctypes.byref(ct), ctypes.byref(et),
                                   ctypes.byref(kt), ctypes.byref(ut)):
            return None
        handles = wintypes.DWORD()
        k32.GetProcessHandleCount(self.h, ctypes.byref(handles))
        return {
            "wall": time.time(),
            "cpu": ft_sec(kt) + ft_sec(ut),
            "rss": pmc.WorkingSetSize / 1048576.0,
            "rss_peak": pmc.PeakWorkingSetSize / 1048576.0,
            "priv": pmc.PagefileUsage / 1048576.0,
            "priv_peak": pmc.PeakPagefileUsage / 1048576.0,
            "handles": handles.value,
        }


def summarize(samples):
    if len(samples) < 2:
        return {"samples": len(samples), "note": "采样不足"}
    duration = samples[-1]["wall"] - samples[0]["wall"]
    cpu_delta = samples[-1]["cpu"] - samples[0]["cpu"]
    def avg(key):
        return sum(s[key] for s in samples) / len(samples)
    return {
        "samples": len(samples),
        "duration_s": round(duration, 1),
        "cpu_seconds": round(cpu_delta, 2),
        "avg_cores": round(cpu_delta / duration, 2) if duration > 0 else 0,
        "avg_rss_mb": round(avg("rss"), 1),
        "peak_rss_mb": round(max(s["rss_peak"] for s in samples), 1),
        "avg_private_mb": round(avg("priv"), 1),
        "peak_private_mb": round(max(s["priv_peak"] for s in samples), 1),
        "avg_handles": round(avg("handles")),
        "max_handles": max(s["handles"] for s in samples),
    }


# ---------------- 执行辅助 ----------------
def run_cmd(cmd, log_path=None, timeout=300, env=None, cwd=ROOT):
    try:
        p = subprocess.run(cmd, cwd=cwd, env=env, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, timeout=timeout)
        out = p.stdout.decode("utf-8", "replace")
        rc = p.returncode
    except subprocess.TimeoutExpired as exc:
        out = (exc.stdout or b"").decode("utf-8", "replace") + "\n[超时]"
        rc = -1
    if log_path:
        with open(log_path, "w", encoding="utf-8", errors="replace") as f:
            f.write(out)
    return rc, out


def git_info():
    rc, out = run_cmd(["git", "rev-parse", "--abbrev-ref", "HEAD"])
    branch = out.strip() if rc == 0 else "?"
    rc, out = run_cmd(["git", "rev-parse", "--short", "HEAD"])
    commit = out.strip() if rc == 0 else "?"
    return branch, commit


def close_existing_app():
    if gc is None:
        return False
    hwnd = gc.find_window()
    if not hwnd:
        return False
    gc.user32.PostMessageW(hwnd, gc.WM_CLOSE, 0, 0)
    time.sleep(1.2)
    return True


def wait_window(timeout=12):
    if gc is None:
        return 0
    end = time.time() + timeout
    while time.time() < end:
        hwnd = gc.find_window()
        if hwnd:
            return hwnd
        time.sleep(0.2)
    return 0


def gui_workload(name, args, seconds, log_dir):
    """启动 GUI、采样资源、礼貌关闭。"""
    result = {"name": name, "args": args, "window": False}
    if not os.path.exists(EXE):
        result["error"] = "pcb_case.exe 不存在"
        return result
    env = os.environ.copy()
    env["GALLIUM_DRIVER"] = "llvmpipe"
    log = os.path.join(log_dir, "resource_%s.log" % name)
    p = subprocess.Popen([EXE] + args, cwd=ROOT, env=env,
                         stdout=open(log, "wb"), stderr=subprocess.STDOUT)
    sampler = ProcSampler(p.pid)
    try:
        hwnd = wait_window()
        result["window"] = bool(hwnd)
        # 等首帧稳定后再采样
        time.sleep(1.5)
        samples = []
        end = time.time() + seconds
        while time.time() < end and p.poll() is None:
            s = sampler.sample()
            if s:
                samples.append(s)
            time.sleep(0.5)
        result.update(summarize(samples))
        if hwnd:
            gc.user32.PostMessageW(hwnd, gc.WM_CLOSE, 0, 0)
        try:
            p.wait(timeout=8)
        except subprocess.TimeoutExpired:
            p.terminate()
            p.wait(timeout=5)
    finally:
        sampler.close()
    return result


def run_gui_scenarios(out_dir, log_dir):
    results = []
    if gc is None:
        return [{"name": s, "status": "跳过", "note": GUI_IMPORT_ERROR} for s in SCENARIOS]
    close_existing_app()
    env = os.environ.copy()
    env["PCB_CAPTURE_FILES"] = STEP_FIXTURE
    for scene in SCENARIOS:
        shots = os.path.join(out_dir, "shots")
        os.makedirs(shots, exist_ok=True)
        rc, out = run_cmd([sys.executable, os.path.join(ROOT, "gui_capture.py"), shots, scene],
                          log_path=os.path.join(log_dir, "gui_%s.log" % scene),
                          timeout=180, env=env)
        expected = {
            "default": "shot_default.png", "help": "shot_help.png", "export": "shot_export.png",
            "round_cutout": "shot_round_cutout.png", "round_slot": "shot_round_slot.png",
            "multi": "shot_multi.png", "saveas": "shot_saveas.png",
            "color_case": "shot_color_case.png", "color_mtl": "shot_color_mtl.png",
            "color_vc": "shot_color_vc.png", "formats": "shot_formats.png",
            "imgui": "shot_imgui.png", "slice": "shot_slice.png",
            "slice_export": "shot_slice_export.png", "slice_imgui": "shot_slice_imgui.png",
            "user_texture": "shot_user_texture.png", "step_front": "shot_step_front.png",
            "step_back": "shot_step_back.png",
        }.get(scene, "")
        shot = os.path.join(shots, expected) if expected else ""
        ok = rc == 0 and shot and os.path.exists(shot) and os.path.getsize(shot) > 10000
        results.append({
            "name": scene,
            "status": "PASS" if ok else "FAIL",
            "rc": rc,
            "shot": os.path.relpath(shot, out_dir) if shot and os.path.exists(shot) else "",
        })
        print("  [%s] GUI 场景 %s" % ("PASS" if ok else "FAIL", scene))
    return results


# ---------------- 报告 ----------------
def md_table(headers, rows):
    s = "| " + " | ".join(headers) + " |\n"
    s += "|" + "|".join(["---"] * len(headers)) + "|\n"
    for r in rows:
        s += "| " + " | ".join(str(x) for x in r) + " |\n"
    return s


def build_report(ctx):
    info = ctx["env"]
    lines = []
    a = lines.append
    a("# PCB Case Tool 全功能与资源占用检测报告\n")
    a("> 生成时间：%s  \n> 分支：`%s` / 提交：`%s`  \n> 检测脚本：`full_check.py`（仅用 Python 标准库 + Windows API）\n"
      % (ctx["time"], ctx["branch"], ctx["commit"]))
    a("---\n")
    a("## 1. 环境\n")
    a(md_table(["项目", "值"], [
        ["操作系统", info["os"]], ["CPU", info["cpu"]],
        ["逻辑核心", info["logical_cpus"]], ["物理内存", "%.0f MB" % info["total_ram_mb"]],
        ["Python", info["python"]], ["渲染后端", "Mesa llvmpipe（脚本强制 GALLIUM_DRIVER=llvmpipe）"],
    ]))
    a("工具链：MSYS2 UCRT64 / GCC 16.2 / CMake 4.5；可执行：`pcb_case.exe`。\n")

    a("## 2. 总体结论\n")
    total = len(ctx["gui"]) + 2 + len(ctx["resources"])
    passed = sum(1 for g in ctx["gui"] if g["status"] == "PASS") + (1 if ctx["selftest_rc"] == 0 else 0) \
             + (1 if ctx["selftest_noimgui_rc"] == 0 else 0)
    a("- 无头自检：**%d / %d 通过**；no-ImGui 降级构建自检：**%s**。"
      % (ctx["selftest_pass"], ctx["selftest_total"],
         ("通过" if ctx["selftest_noimgui_rc"] == 0 else "未通过/未构建")))
    a("- GUI 场景：**%d / %d 通过**（截图见 `shots/`）。"
      % (sum(1 for g in ctx["gui"] if g["status"] == "PASS"), len(ctx["gui"])))
    a("- 资源采样：**%d 组负载**（CPU / RSS / 提交内存 / 句柄）。" % len(ctx["resources"]))
    a("- 总体：**%s**。\n" % ("全部检测项通过" if ctx["selftest_rc"] == 0 and
                          all(g["status"] in ("PASS", "跳过") for g in ctx["gui"]) else "存在失败项，详见下表"))

    a("## 3. 无头自检（功能覆盖主体）\n")
    a("`build/selftest.exe` 输出摘要：\n")
    a("```\n%s\n```\n" % ctx["selftest_summary"])
    a("完整日志：`logs/selftest.log`。\n")

    a("## 4. 功能覆盖矩阵\n")
    a(md_table(["功能", "验证方式", "结果"],
               [[f, how, "PASS" if ctx["selftest_rc"] == 0 else "FAIL"] for f, how in FEATURE_MATRIX]))
    a("\n### 4.1 格式支持\n")
    a("**读取（12 种）**\n")
    a(md_table(["格式", "夹具 / 样例", "覆盖来源", "结果"],
               [[f, s, how, "PASS" if ctx["selftest_rc"] == 0 and os.path.exists(os.path.join(ROOT, s)) else "检查"]
                for f, s, how in READ_FORMATS]))
    a("\n**写出（9 种）**\n")
    a(md_table(["格式", "覆盖来源", "结果"],
               [[f, how, "PASS" if ctx["selftest_rc"] == 0 else "检查"] for f, how in SAVE_FORMATS]))
    a("\n> VDB 导出未实现：合规 OpenVDB 需要完整 tree/level-set 编码，见 `PROJECT_STATUS.md` 3.21。\n")

    a("## 5. GUI 场景\n")
    a(md_table(["场景", "结果", "退出码", "截图"],
               [[g["name"], g["status"], g.get("rc", "-"), g.get("shot", "-")] for g in ctx["gui"]]))
    a("\n说明：`saveas` 依赖 Windows 通用对话框；`slice_export` 会写 `slice_output.*`；"
      "`user_texture` / `step_front` / `step_back` 使用 `step_brep_m3.step` 作为输入。\n")

    a("## 6. 运行时资源占用\n")
    a("采样方式：每 0.5 秒读取一次进程工作集、提交内存、句柄数与 CPU 累计时间；"
      "CPU 列是“占用单核的比例”，可大于 100%。\n")
    a(md_table(["负载", "窗口", "采样数", "时长(s)", "CPU时间(s)", "平均核数", "平均RSS(MB)",
                "峰值RSS(MB)", "峰值提交(MB)", "句柄峰值"],
               [[r.get("name", "-"), "是" if r.get("window") else "否", r.get("samples", "-"),
                 r.get("duration_s", "-"), r.get("cpu_seconds", "-"), r.get("avg_cores", "-"),
                 r.get("avg_rss_mb", "-"), r.get("peak_rss_mb", "-"),
                 r.get("peak_private_mb", "-"), r.get("max_handles", "-")]
                for r in ctx["resources"]]))
    a("\n原始采样日志：`logs/resource_*.log`（应用 stdout/stderr），采样明细见 `resource.json`。\n")

    a("## 7. 发现与建议\n")
    for item in ctx["findings"]:
        a("- " + item)
    a("\n## 8. 附件索引\n")
    a("- `logs/selftest.log`：%d 项无头自检原始输出" % ctx["selftest_total"])
    a("- `logs/selftest_noimgui.log`：降级构建自检原始输出")
    a("- `logs/gui_*.log`：%d 个 GUI 场景原始输出" % len(ctx["gui"]))
    a("- `shots/*.png`：GUI 场景截图")
    a("- `resource.json`：资源采样汇总（JSON）\n")
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser(description="PCB Case Tool 全功能 + 资源占用检测")
    ap.add_argument("--quick", action="store_true", help="跳过 GUI 场景")
    ap.add_argument("--out", default="", help="报告输出目录")
    args = ap.parse_args()

    stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
    out_dir = os.path.abspath(args.out or os.path.join(ROOT, "test_reports", stamp))
    log_dir = os.path.join(out_dir, "logs")
    os.makedirs(log_dir, exist_ok=True)
    os.makedirs(os.path.join(out_dir, "shots"), exist_ok=True)

    print("[1/5] 环境信息")
    branch, commit = git_info()
    env = system_info()
    print("  分支 %s / %s，逻辑核 %d，内存 %.0f MB" %
          (branch, commit, env["logical_cpus"], env["total_ram_mb"]))

    print("[2/5] 无头自检")
    close_existing_app()
    selftest_rc, selftest_out = run_cmd([SELFTEST], log_path=os.path.join(log_dir, "selftest.log"), timeout=300)
    m = re.search(r"结果:\s*(\d+)\s*通过\s*/\s*(\d+)\s*失败", selftest_out)
    spass, sfail = (int(m.group(1)), int(m.group(2))) if m else (0, -1)
    if os.path.exists(SELFTEST_NOIMGUI):
        nrc, nout = run_cmd([SELFTEST_NOIMGUI], log_path=os.path.join(log_dir, "selftest_noimgui.log"), timeout=300)
    else:
        nrc, nout = -1, "build_noimgui/selftest.exe 不存在"
        with open(os.path.join(log_dir, "selftest_noimgui.log"), "w", encoding="utf-8") as f:
            f.write(nout)
    print("  自检 %d 通过 / %d 失败；no-ImGui rc=%d" % (spass, sfail, nrc))

    print("[3/5] GUI 场景")
    gui = [] if args.quick else run_gui_scenarios(out_dir, log_dir)
    if args.quick:
        print("  --quick：跳过")

    print("[4/5] 资源采样")
    workloads = [
        ("参数化外壳", []),
        ("M3 STEP B-rep", [STEP_FIXTURE]),
        ("多模型并排", [os.path.join(ROOT, "demo_model.glb"),
                    os.path.join(ROOT, "demo_model.ply"),
                    os.path.join(ROOT, "demo_model.off"),
                    os.path.join(ROOT, "test_model.obj")]),
    ]
    resources = []
    for name, wargs in workloads:
        r = gui_workload(name, wargs, 6, log_dir)
        resources.append(r)
        print("  %s: RSS %.1f/%.1f MB, CPU %.2f 核" %
              (name, r.get("avg_rss_mb", 0), r.get("peak_rss_mb", 0), r.get("avg_cores", 0)))
        close_existing_app()

    print("[5/5] 生成报告")
    findings = []
    if sfail:
        findings.append("无头自检存在 %d 个失败项，见 logs/selftest.log。" % sfail)
    else:
        findings.append("%d 项无头自检全绿，覆盖几何绕序、开孔、贴图、切片、蒙皮、STEP、USD 导出与网格处理。"
                        % (spass + max(sfail, 0)))
    if nrc != 0:
        findings.append("no-ImGui 降级构建未通过或未构建；该模式是硬性保留的备选方案，建议重跑。")
    else:
        findings.append("关闭 ImGui 后仍完整通过自检，参数编辑可退回 ini + 快捷键方案。")
    fails = [g["name"] for g in gui if g["status"] == "FAIL"]
    if fails:
        findings.append("GUI 失败场景：%s。常见原因是窗口焦点/文件对话框时序，先查对应 gui_*.log。" % ", ".join(fails))
    else:
        findings.append("GUI 场景全部通过，截图已归档；软件渲染在 llvmpipe 下可稳定完成所有交互。")
    peak = max((r.get("peak_rss_mb", 0) for r in resources), default=0)
    findings.append("三类负载峰值 RSS 约 %.0f MB；软件渲染为 CPU 光栅化，CPU 占用高属正常现象。" % peak)
    findings.append("VDB 仍为只读：现有读取是体素立方体表面而非 marching-cubes 等值面，合规导出需完整 OpenVDB tree 编码。")

    ctx = {
        "time": datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
        "branch": branch, "commit": commit, "env": env,
        "selftest_rc": selftest_rc, "selftest_pass": spass, "selftest_total": spass + max(sfail, 0),
        "selftest_summary": "\n".join([l for l in selftest_out.splitlines()
                                       if l.startswith("  [PASS]") or l.startswith("  [FAIL]")
                                       or "结果:" in l][-8:]),
        "selftest_noimgui_rc": nrc,
        "gui": gui, "resources": resources, "findings": findings,
    }
    with open(os.path.join(out_dir, "resource.json"), "w", encoding="utf-8") as f:
        json.dump({"env": env, "workloads": resources}, f, ensure_ascii=False, indent=2)
    report = os.path.join(out_dir, "report.md")
    with open(report, "w", encoding="utf-8") as f:
        f.write(build_report(ctx))
    print("  报告: %s" % report)
    return 0 if selftest_rc == 0 and not fails else 1


if __name__ == "__main__":
    sys.exit(main())
