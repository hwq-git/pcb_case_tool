#!/usr/bin/env bash
# 使用 Mesa 软件渲染（llvmpipe）运行，适用于无独显 / 远程桌面 / 老核显环境。
set -e
cd "$(dirname "$0")"
export GALLIUM_DRIVER=llvmpipe

MESA_GL=/c/msys64/ucrt64/bin/opengl32.dll
if [ -f "$MESA_GL" ]; then cp -f "$MESA_GL" ./opengl32.dll; fi
cp -f /c/msys64/ucrt64/bin/glew32.dll . 2>/dev/null || true
cp -f /c/msys64/ucrt64/bin/glfw3.dll . 2>/dev/null || true
cp -f /c/msys64/ucrt64/bin/zlib1.dll . 2>/dev/null || true

./pcb_case.exe "$@"
