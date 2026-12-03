# -*- coding: utf-8 -*-
"""GUI 实拍工具：启动 pcb_case.exe，模拟按键/拖放，用 GDI 截屏写 PNG（无 PIL 依赖）。
用法: python gui_capture.py <输出目录> [场景名...]
场景: default / help / export / round_cutout / round_slot / multi / color_case / color_mtl / color_vc
      / formats / imgui / slice / slice_export / slice_imgui / user_texture
user_texture 用环境变量 PCB_CAPTURE_FILES 指定文件（分号分隔），可放模型 + 外置贴图。
"""
import ctypes
import os
import sys
import time
import struct
import zlib
import shutil
import subprocess
from ctypes import wintypes

ROOT = os.path.dirname(os.path.abspath(__file__))
user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

user32.GetDC.restype = wintypes.HDC
user32.GetDC.argtypes = [wintypes.HWND]
user32.ReleaseDC.argtypes = [wintypes.HWND, wintypes.HDC]
user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.SetForegroundWindow.argtypes = [wintypes.HWND]
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.keybd_event.argtypes = [ctypes.c_ubyte, ctypes.c_ubyte, wintypes.DWORD, ctypes.c_void_p]
user32.MapVirtualKeyW.argtypes = [wintypes.UINT, wintypes.UINT]
user32.MapVirtualKeyW.restype = wintypes.UINT
gdi32.CreateCompatibleDC.restype = wintypes.HDC
gdi32.CreateCompatibleDC.argtypes = [wintypes.HDC]
gdi32.CreateCompatibleBitmap.restype = wintypes.HBITMAP
gdi32.CreateCompatibleBitmap.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int]
gdi32.SelectObject.restype = ctypes.c_void_p
gdi32.SelectObject.argtypes = [wintypes.HDC, ctypes.c_void_p]
gdi32.BitBlt.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                         wintypes.HDC, ctypes.c_int, ctypes.c_int, wintypes.DWORD]
gdi32.DeleteObject.argtypes = [ctypes.c_void_p]
gdi32.DeleteDC.argtypes = [wintypes.HDC]
kernel32.GlobalAlloc.restype = ctypes.c_void_p
kernel32.GlobalAlloc.argtypes = [wintypes.UINT, ctypes.c_size_t]
kernel32.GlobalLock.restype = ctypes.c_void_p
kernel32.GlobalLock.argtypes = [ctypes.c_void_p]
kernel32.GlobalUnlock.argtypes = [ctypes.c_void_p]
kernel32.GlobalFree.restype = ctypes.c_void_p
kernel32.GlobalFree.argtypes = [ctypes.c_void_p]

WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
SRCCOPY = 0x00CC0020
WM_DROPFILES = 0x0233
WM_CLOSE = 0x0010
KEYEVENTF_KEYUP = 2


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wintypes.DWORD), ("biWidth", ctypes.c_long),
                ("biHeight", ctypes.c_long), ("biPlanes", wintypes.WORD),
                ("biBitCount", wintypes.WORD), ("biCompression", wintypes.DWORD),
                ("biSizeImage", wintypes.DWORD), ("biXPelsPerMeter", ctypes.c_long),
                ("biYPelsPerMeter", ctypes.c_long), ("biClrUsed", wintypes.DWORD),
                ("biClrImportant", wintypes.DWORD)]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", wintypes.DWORD * 3)]


# 64 位下句柄必须显式声明，否则 ctypes 默认按 c_int 传参会截断（曾导致拖放模拟失败）
gdi32.GetDIBits.argtypes = [wintypes.HDC, wintypes.HBITMAP, wintypes.UINT, wintypes.UINT,
                            ctypes.c_void_p, ctypes.POINTER(BITMAPINFO), wintypes.UINT]
gdi32.GetDIBits.restype = ctypes.c_int
user32.EnumWindows.argtypes = [WNDENUMPROC, wintypes.LPARAM]
user32.EnumWindows.restype = wintypes.BOOL
user32.EnumChildWindows.argtypes = [wintypes.HWND, WNDENUMPROC, wintypes.LPARAM]
user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.SetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPCWSTR]
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]


def find_window(deadline=25):
    found = []
    def cb(hwnd, _):
        if not user32.IsWindowVisible(hwnd):
            return True
        buf = ctypes.create_unicode_buffer(512)
        user32.GetWindowTextW(hwnd, buf, 512)
        if "PCB Case Tool" in buf.value:
            found.append(hwnd)
        return True
    end = time.time() + deadline
    while time.time() < end and not found:
        user32.EnumWindows(WNDENUMPROC(cb), 0)
        if not found:
            time.sleep(0.3)
    return found[0] if found else None


def write_png(path, w, h, bgra):
    raw = bytearray()
    for y in range(h):
        row = bgra[y * w * 4:(y + 1) * w * 4]
        rgb = bytearray(w * 3)
        rgb[0::3] = row[2::4]
        rgb[1::3] = row[1::4]
        rgb[2::3] = row[0::4]
        raw.append(0)
        raw.extend(rgb)
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
                + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b""))


def capture(hwnd, path):
    rect = wintypes.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rect))
    w, h = rect.right - rect.left, rect.bottom - rect.top
    hdc = user32.GetDC(hwnd)
    memdc = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
    old = gdi32.SelectObject(memdc, bmp)
    gdi32.BitBlt(memdc, 0, 0, w, h, hdc, 0, 0, SRCCOPY)
    bi = BITMAPINFO()
    bi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bi.bmiHeader.biWidth = w
    bi.bmiHeader.biHeight = -h          # 负数：首行即屏幕顶行，不要再做翻转
    bi.bmiHeader.biPlanes = 1
    bi.bmiHeader.biBitCount = 32
    bi.bmiHeader.biCompression = 0
    buf = (ctypes.c_ubyte * (w * h * 4))()
    gdi32.GetDIBits(memdc, bmp, 0, h, buf, ctypes.byref(bi), 0)
    write_png(path, w, h, bytes(buf))
    gdi32.SelectObject(memdc, old)
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(memdc)
    user32.ReleaseDC(hwnd, hdc)
    print("  截图:", path, "%dx%d" % (w, h))


def key(vk, shift=False, ctrl=False):
    if shift:
        user32.keybd_event(0x10, 0, 0, 0)
    if ctrl:
        user32.keybd_event(0x11, 0, 0, 0)
    user32.keybd_event(vk, 0, 0, 0)
    time.sleep(0.08)
    user32.keybd_event(vk, 0, KEYEVENTF_KEYUP, 0)
    if ctrl:
        user32.keybd_event(0x11, 0, KEYEVENTF_KEYUP, 0)
    if shift:
        user32.keybd_event(0x10, 0, KEYEVENTF_KEYUP, 0)
    time.sleep(0.35)


def drag(dx, dy, steps=16):
    """左键拖动旋转相机：main.cpp 中 dx/dy * 0.008 弧度。"""
    x, y = 520, 340
    user32.SetCursorPos(x, y)
    time.sleep(0.1)
    user32.mouse_event(0x0002, 0, 0, 0, 0)   # LEFTDOWN
    for i in range(1, steps + 1):
        user32.SetCursorPos(x + dx * i // steps, y + dy * i // steps)
        time.sleep(0.03)
    user32.mouse_event(0x0004, 0, 0, 0, 0)   # LEFTUP
    time.sleep(0.5)


def drop_files(hwnd, paths):
    # DROPFILES: pFiles=20, pt(8), fNC(4), fWide(4)，之后是 UTF-16LE 路径 + 双 NUL
    text = "".join(p + "\0" for p in paths) + "\0"
    payload = struct.pack("<IiiII", 20, 0, 0, 0, 1) + text.encode("utf-16-le")
    h = kernel32.GlobalAlloc(0x0002 | 0x0040, len(payload))
    ptr = kernel32.GlobalLock(h)
    ctypes.memmove(ptr, payload, len(payload))
    kernel32.GlobalUnlock(h)
    user32.PostMessageW(hwnd, WM_DROPFILES, ctypes.c_void_p(h).value, 0)
    time.sleep(1.2)


def find_child_by_class(parent, cls):
    found = []
    def cb(h, _):
        buf = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(h, buf, 256)
        if buf.value == cls:
            found.append(h)
        return True
    user32.EnumChildWindows(parent, WNDENUMPROC(cb), 0)
    return found[0] if found else None


def find_dialog(keyword, deadline=10):
    found = []
    def cb(hwnd, _):
        buf = ctypes.create_unicode_buffer(512)
        user32.GetWindowTextW(hwnd, buf, 512)
        if keyword in buf.value:
            found.append(hwnd)
        return True
    end = time.time() + deadline
    while time.time() < end and not found:
        user32.EnumWindows(WNDENUMPROC(cb), 0)
        if not found:
            time.sleep(0.2)
    return found[0] if found else None


def set_clipboard(text):
    user32.OpenClipboard.argtypes = [wintypes.HWND]
    user32.EmptyClipboard.argtypes = []
    user32.SetClipboardData.argtypes = [wintypes.UINT, ctypes.c_void_p]
    user32.SetClipboardData.restype = ctypes.c_void_p
    user32.CloseClipboard.argtypes = []
    data = text.encode("utf-16-le") + b"\x00\x00"
    h = kernel32.GlobalAlloc(0x0002, len(data))
    p = kernel32.GlobalLock(h)
    ctypes.memmove(p, data, len(data))
    kernel32.GlobalUnlock(h)
    user32.OpenClipboard(0)
    user32.EmptyClipboard()
    user32.SetClipboardData(13, h)      # CF_UNICODETEXT，成功后句柄归系统所有
    user32.CloseClipboard()


def saveas_dialog(path):
    """在 Ctrl+S 弹出的另存为对话框里输入完整路径并确认保存"""
    dlg = find_dialog("导出模型")
    if not dlg:
        print("  [失败] 未找到另存为对话框")
        return False
    user32.SetForegroundWindow(dlg)
    time.sleep(0.4)
    # 通用对话框内部有文件名缓存，SetWindowText 改控件文本不会同步；
    # 把完整路径放剪贴板，用 Ctrl+V 粘进默认聚焦的文件名框最可靠
    set_clipboard(path)
    key(0x56, ctrl=True)
    time.sleep(0.4)
    key(0x0D)                           # Enter = 保存
    time.sleep(1.2)
    return True


class App:
    def __init__(self, args=()):
        env = os.environ.copy()
        env["GALLIUM_DRIVER"] = "llvmpipe"
        self.log = open(os.path.join(ROOT, "gui_capture.log"), "w", encoding="utf-8", errors="replace")
        self.proc = subprocess.Popen([os.path.join(ROOT, "pcb_case.exe")] + list(args),
                                     cwd=ROOT, env=env, stdout=self.log, stderr=subprocess.STDOUT)
        self.hwnd = find_window()
        if not self.hwnd:
            raise RuntimeError("窗口未出现")
        user32.SetForegroundWindow(self.hwnd)
        # 默认 2s 够看外壳（704 面）；真实 STEP 装配体（约 2 万面）在 llvmpipe 上
        # 解析 + 首帧会超时，之后拍到的是窗口背景色。用 PCB_CAPTURE_WAIT 调大。
        time.sleep(float(os.environ.get("PCB_CAPTURE_WAIT", "2.0")))
        print("  窗口 HWND:", self.hwnd)

    def shot(self, path):
        capture(self.hwnd, path)

    def close(self):
        user32.PostMessageW(self.hwnd, WM_CLOSE, 0, 0)
        try:
            self.proc.wait(timeout=6)
        except subprocess.TimeoutExpired:
            self.proc.terminate()
        self.log.close()


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "gui_shots")
    scenes = sys.argv[2:] or ["default", "help", "export", "round_cutout", "round_slot", "multi", "saveas",
                              "color_case", "color_mtl", "color_vc"]
    os.makedirs(out, exist_ok=True)

    for scene in scenes:
        print("[场景]", scene)
        if scene in ("default", "help", "export", "multi", "saveas", "imgui", "formats",
                     "slice", "slice_export", "slice_imgui"):
            app = App()
        elif scene == "round_cutout":
            app = App(["config_round_cutout.ini"])
        elif scene == "round_slot":
            app = App(["config_round_slot.ini"])
        elif scene == "color_case":
            app = App(["config_colors.ini"])
        elif scene == "color_mtl":
            app = App(["test_color_model.obj"])
        elif scene == "color_vc":
            app = App(["test_vertex_color.obj"])
        elif scene in ("user_texture", "step_front", "step_back"):
            raw = os.environ.get("PCB_CAPTURE_FILES", "")
            paths = [p for p in raw.split(";") if p]
            if not paths:
                raise ValueError("user_texture 需要设置 PCB_CAPTURE_FILES（分号分隔路径）")
            app = App(paths)
            if scene == "step_front":
                # 默认 yaw=0.7 / pitch=0.32，拖回 yaw=0 / pitch=0 的正视图
                drag(-88, -40)
            elif scene == "step_back":
                # 从默认视角转到背面（yaw 约 -2.4），检查背面倒角是否有缺面
                drag(-390, -40)
        else:
            raise ValueError("未知场景 " + scene)
        try:
            if scene == "default":
                app.shot(os.path.join(out, "shot_default.png"))
            elif scene == "help":
                key(0x48)   # H
                app.shot(os.path.join(out, "shot_help.png"))
            elif scene == "export":
                key(0x53)                 # S   -> case_output.stl
                key(0x45)                 # E   -> case_output.obj
                key(0x53, shift=True)     # Shift+S -> case_bottom/lid.stl
                key(0x45, shift=True)     # Shift+E -> case_bottom/lid.obj
                app.shot(os.path.join(out, "shot_export.png"))
                for name in ("case_output.stl", "case_output.obj", "case_bottom.stl",
                             "case_lid.stl", "case_bottom.obj", "case_lid.obj"):
                    p = os.path.join(ROOT, name)
                    print("  %-20s %s" % (name, os.path.getsize(p) if os.path.exists(p) else "缺失!"))
            elif scene in ("round_cutout", "round_slot"):
                app.shot(os.path.join(out, "shot_%s.png" % scene))
            elif scene in ("color_case", "color_mtl", "color_vc"):
                app.shot(os.path.join(out, "shot_%s.png" % scene))
                if scene != "color_case":
                    key(0x43)   # C：关闭顶点颜色，拍一张对照图
                    app.shot(os.path.join(out, "shot_%s_off.png" % scene))
            elif scene == "multi":
                # 先造出几个可拖入的模型文件
                key(0x53)
                key(0x45)
                extra = os.path.join(ROOT, "gui_extra.obj")
                shutil.copyfile(os.path.join(ROOT, "test_model.obj"), extra)
                paths = [os.path.join(ROOT, "test_model.obj"),
                         os.path.join(ROOT, "case_output.stl"), extra]
                drop_files(app.hwnd, paths)
                app.shot(os.path.join(out, "shot_multi.png"))
                key(0xDD)   # ]  切换到第 1 个模型
                app.shot(os.path.join(out, "shot_switch.png"))
                key(0x53)   # S 导出导入模型
                print("  model_export.stl:",
                      os.path.getsize(os.path.join(ROOT, "model_export.stl"))
                      if os.path.exists(os.path.join(ROOT, "model_export.stl")) else "缺失!")
            elif scene == "saveas":
                custom = os.path.join(ROOT, "my_custom_name.obj")
                if os.path.exists(custom):
                    os.remove(custom)
                key(0x53, ctrl=True)          # Ctrl+S 弹出另存为
                saveas_dialog(custom)
                app.shot(os.path.join(out, "shot_saveas.png"))
                if os.path.exists(custom):
                    with open(custom, "r", encoding="utf-8", errors="replace") as f:
                        first = f.readline().strip()
                    print("  my_custom_name.obj:", os.path.getsize(custom), "字节, 首行:", first)
                else:
                    print("  my_custom_name.obj: 缺失!")
            elif scene == "imgui":
                key(0x49)   # I：打开 ImGui 参数面板
                app.shot(os.path.join(out, "shot_imgui.png"))
                key(0x49)   # I：再次按下应关闭面板
                app.shot(os.path.join(out, "shot_imgui_closed.png"))
            elif scene == "slice":
                key(0x4C)   # L：首次自动生成切片并叠加轮廓预览
                time.sleep(3.0)   # 无优化构建的切片 + llvmpipe 首帧可能超过 0.35s
                app.shot(os.path.join(out, "shot_slice.png"))
                key(0xBE)   # . ：下一层（橙色当前层 / 蓝色相邻层）
                time.sleep(1.0)
                app.shot(os.path.join(out, "shot_slice_next.png"))
                key(0x4C)   # L：关闭切片预览，拍对照图
                time.sleep(1.0)
                app.shot(os.path.join(out, "shot_slice_off.png"))
            elif scene == "slice_export":
                key(0x4C)   # L：确保切片已生成
                key(0x50)   # P：G-code
                key(0x50, shift=True)            # Shift+P：SVG
                key(0x50, shift=True, ctrl=True) # Ctrl+Shift+P：DXF
                app.shot(os.path.join(out, "shot_slice_export.png"))
                for name in ("slice_output.gcode", "slice_output.svg", "slice_output.dxf"):
                    p = os.path.join(ROOT, name)
                    print("  %-20s %s" % (name, os.path.getsize(p) if os.path.exists(p) else "缺失!"))
            elif scene == "slice_imgui":
                key(0x49)   # I：打开 ImGui 参数面板（切片区默认展开在最上方）
                app.shot(os.path.join(out, "shot_slice_imgui.png"))
            elif scene == "user_texture":
                app.shot(os.path.join(out, "shot_user_texture.png"))
            elif scene == "step_front":
                app.shot(os.path.join(out, "shot_step_front.png"))
            elif scene == "step_back":
                app.shot(os.path.join(out, "shot_step_back.png"))
            elif scene == "formats":
                exts = ("ply", "off", "glb", "gltf")
                paths = [os.path.join(ROOT, "demo_model." + e) for e in exts]
                missing = [p for p in paths if not os.path.exists(p)]
                if missing:
                    print("  [失败] 缺少演示模型:", missing)
                else:
                    drop_files(app.hwnd, paths)
                    app.shot(os.path.join(out, "shot_formats.png"))
                    key(0x53)   # S：导出为 model_export.stl，验证原始网格回写
        finally:
            app.close()
    for tmp in ("gui_extra.obj", "my_custom_name.obj"):
        p = os.path.join(ROOT, tmp)
        if os.path.exists(p):
            os.remove(p)
    print("完成，输出目录:", out)


if __name__ == "__main__":
    main()
