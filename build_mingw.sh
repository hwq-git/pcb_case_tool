#!/usr/bin/env bash
set -e
cd "$(dirname "$0")"
rm -rf build
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build -j4
# 不吞掉错误：exe 被运行中的进程锁住时必须报错，避免一直运行旧版本
cp build/pcb_case.exe ./pcb_case.exe
echo "构建完成: pcb_case.exe"
