#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
python3 "$root/switch-runtime/prepare.py"
python3 "$root/full-runtime/prepare_gx.py"
python3 "$root/full-runtime/prepare_thp.py"
python3 "$root/full-runtime/prepare_hle.py"
python3 "$root/switch-runtime/fs/prepare.py"
python3 "$root/switch-runtime/prepare_card_writer.py"
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
out="$root/private/switch-runtime"
cmake -S "$root/switch-runtime" -B "$out/build" -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" -DCMAKE_BUILD_TYPE=Release > "$out/configure.log" 2>&1
cmake --build "$out/build" -j4 > "$out/build.log" 2>&1
sha256sum "$out/lostkingdoms2-switch.nro" | tee "$out/checksum.txt"
