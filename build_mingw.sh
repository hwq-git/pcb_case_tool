#!/usr/bin/env bash
set -e
cd "$(dirname "$0")"
rm -rf build
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build -j4
# 每次编译都跑一遍回归自检：配置解析、几何绕序、开孔有效性、STL/OBJ 回读
echo "--- 回归自检 ---"
./build/selftest.exe
# 不吞掉错误：exe 被运行中的进程锁住时必须报错，避免一直运行旧版本
cp build/pcb_case.exe ./pcb_case.exe
# 新格式解析器（FBX 压缩数组 / USDZ / VDB）用 zlib，运行时 DLL 放项目根目录
cp -f /c/msys64/ucrt64/bin/zlib1.dll ./zlib1.dll 2>/dev/null || true
echo "构建完成: pcb_case.exe"
