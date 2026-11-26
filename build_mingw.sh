#!/usr/bin/env bash
set -e
cd "$(dirname "$0")"
rm -rf build
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build -j4
cp build/pcb_case.exe ./pcb_case.exe 2>/dev/null || true
echo "构建完成: pcb_case.exe"
