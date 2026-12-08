#!/usr/bin/env bash
# -*- coding: utf-8 -*-
# Linux 一键打包脚本：编译 + 收集动态库依赖 + 打包 tar.gz
#
# 用法（在项目根目录）：
#   bash tools/release_linux.sh v1.1.0              # 编译 + 打包
#   bash tools/release_linux.sh v1.1.0 --no-build   # 跳过编译，用现有 build/pcb_case
#
# 产物：
#   release/pcb_case_tool_linux_<version>/  （完整目录）
#   release/pcb_case_tool_linux_<version>.tar.gz
#
# 说明：
#   - Linux 下 OpenGL 走系统 Mesa（自动选择硬件加速或 llvmpipe 软渲染），
#     不像 Windows 需要打包 Mesa DLL，因此 Linux 只有单包。
#   - 依赖闭包用 ldd 递归收集（类似 Windows 的 objdump 扫描）。
#   - 系统库（libc/libm/libGL/libX*/libdl 等）不打包，由目标机器系统提供。

set -euo pipefail

VERSION="${1:?用法: release_linux.sh <版本号> [--no-build]}"
NO_BUILD=0
if [ "${2:-}" = "--no-build" ]; then
    NO_BUILD=1
fi

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

OUT="release/pcb_case_tool_linux_${VERSION}"

# 1) 编译
if [ "$NO_BUILD" -eq 0 ]; then
    echo "=== 1/4 编译 ==="
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DPCB_ENABLE_IMGUI=ON
    cmake --build build
fi

if [ ! -f "build/pcb_case" ]; then
    echo "[ERROR] 找不到 build/pcb_case，请先编译（去掉 --no-build）。" >&2
    exit 1
fi

# 2) 依赖闭包收集（ldd 递归）
echo "=== 2/4 收集动态库依赖 ==="

# 系统库前缀：这些由目标机器系统提供，不打包
SYSTEM_PREFIXES=(
    "linux-vdso"
    "libc.so" "libm.so" "libdl.so" "libpthread.so" "librt.so"
    "libGL.so" "libGLX.so" "libGLdispatch.so" "libOpenGL.so" "libEGL.so" "libGLES"
    "libX11.so" "libXrandr.so" "libXinerama.so" "libXcursor.so" "libXi.so" "libXext.so" "libXxf86vm.so" "libXfixes.so"
    "libxcb.so" "libXau.so" "libXdmcp.so" "libwayland" "libdrm.so" "libgbm.so" "libglapi.so"
    "libgcc_s.so" "libstdc++.so" "libz.so" "libzstd.so" "libexpat.so" "libffi.so"
    "libbsd.so" "libmd.so" "libnss" "libresolv.so" "ld-linux"
)

is_system() {
    local name="$1"
    for p in "${SYSTEM_PREFIXES[@]}"; do
        case "$name" in
            "$p"*) return 0 ;;
        esac
    done
    return 1
}

# 递归收集非系统依赖的真实路径
declare -A SEEN
declare -a PENDING
PENDING+=("build/pcb_case")

collect() {
    local f="$1"
    ldd "$f" 2>/dev/null | while IFS= read -r line; do
        # 形如:  libfoo.so.1 => /path/libfoo.so.1 (0x...)
        local name path
        name=$(echo "$line" | awk '{print $1}')
        path=$(echo "$line" | awk -F'=> ' '{print $2}' | awk '{print $1}')
        [ -z "$path" ] && continue
        [ "${path:0:1}" = "/" ] || continue
        if is_system "$name"; then
            continue
        fi
        echo "$name|$path"
    done
}

# BFS 递归
declare -A RESOLVED
for _ in {1..50}; do
    NEW=()
    for p in "${PENDING[@]}"; do
        while IFS= read -r entry; do
            [ -z "$entry" ] && continue
            name="${entry%%|*}"
            path="${entry##*|}"
            key="$name"
            if [ -z "${RESOLVED[$key]:-}" ]; then
                RESOLVED["$key"]="$path"
                NEW+=("$path")
            fi
        done < <(collect "$p")
    done
    if [ ${#NEW[@]} -eq 0 ]; then
        break
    fi
    PENDING=("${NEW[@]}")
done

# 3) 组装目录
echo "=== 3/4 组装发布目录 ==="
rm -rf "$OUT"
mkdir -p "$OUT/lib"

cp build/pcb_case "$OUT/pcb_case"

for name in "${!RESOLVED[@]}"; do
    cp "${RESOLVED[$name]}" "$OUT/lib/$name"
    echo "  [dep] $name -> ${RESOLVED[$name]}"
done

# 配置文件与示例
for f in config.ini demo_model.glb step_brep_m3.step imgui.ini; do
    [ -f "$f" ] && cp "$f" "$OUT/"
done

# 启动脚本
cat > "$OUT/run.sh" <<'EOF'
#!/usr/bin/env bash
set -e
cd "$(dirname "$0")"
export LD_LIBRARY_PATH="$(pwd)/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec ./pcb_case "$@"
EOF
chmod +x "$OUT/run.sh" "$OUT/pcb_case"

# README.txt
cat > "$OUT/README.txt" <<EOF
PCB Case Tool - Linux (x86_64) ${VERSION}
==========================================

便携轻量的 3D 查看器，产线老电脑稳定运行。免安装、解压即用。

运行
----
    ./run.sh                    # 打开查看器
    ./run.sh model.stl          # 直接打开模型

依赖
----
- 动态库已随包放在 lib/ 目录，run.sh 会自动设置 LD_LIBRARY_PATH。
- 需要系统提供基础图形栈：OpenGL/Mesa、X11（或 Wayland）。绝大多数
  发行版已自带，无需额外安装。

快捷键（常用）
--------------
O 打开 / F5 重建 / S,E 导出 / Ctrl+S 另存为 / C 颜色 / I 面板 / L 切片 / P G-code / H 帮助。

完整性校验
----------
    ./check.sh                  # 校验所有文件是否完整（sha256）
EOF

# 完整性校验三件套（hashes.sha256 + check.sh）
echo "=== 生成完整性校验 ==="
CHECKSUM_LIST=""
while IFS= read -r -d '' f; do
    rel="${f#$OUT/}"
    case "$rel" in
        hashes.sha256|check.sh|check.bat) continue ;;
    esac
    CHECKSUM_LIST="$CHECKSUM_LIST$rel"$'\n'
done < <(find "$OUT" -type f -print0)

{
    echo "# PCB Case Tool 完整性校验清单"
    echo "# 用法：sha256sum -c hashes.sha256"
    printf '%s' "$CHECKSUM_LIST" | while IFS= read -r rel; do
        [ -z "$rel" ] && continue
        printf '%s  %s\n' "$(sha256sum "$OUT/$rel" | awk '{print $1}')" "$rel"
    done
} > "$OUT/hashes.sha256"

cat > "$OUT/check.sh" <<'EOF'
#!/usr/bin/env sh
set -e
cd "$(dirname "$0")"
if command -v sha256sum >/dev/null 2>&1; then
  sha256sum -c hashes.sha256
elif command -v shasum >/dev/null 2>&1; then
  shasum -a 256 -c hashes.sha256
else
  echo "[ERROR] no sha256sum / shasum found."
  exit 1
fi
echo "RESULT: ALL OK."
EOF
chmod +x "$OUT/check.sh"

# 4) 打包 tar.gz
echo "=== 4/4 打包 tar.gz ==="
TARBALL="release/pcb_case_tool_linux_${VERSION}.tar.gz"
rm -f "$TARBALL"
tar -C release -czf "$TARBALL" "pcb_case_tool_linux_${VERSION}"

echo ""
echo "完成："
echo "  目录:   $OUT"
echo "  打包:   $TARBALL ($(du -h "$TARBALL" | cut -f1))"
