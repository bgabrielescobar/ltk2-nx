#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
out="$root/private/portable-runtime"
cap="$root/private/captures/gameplay2"
saves="$root/private/captures/gameplay2-saves"
rm -rf "$cap" "$saves"
mkdir -p "$cap" "$saves"
LIBGL_ALWAYS_SOFTWARE=1 \
MESA_EXTENSION_OVERRIDE="-GL_EXT_shader_framebuffer_fetch -GL_ARM_shader_framebuffer_fetch" \
FB_VERIFY_TEXTURES=0 \
FB_RESIDENT_COPIES=1 \
FB_MERGE_PRIMITIVES=1 \
FB_CAPTURE_EVERY=60 \
GCRT_SAVES="$saves" \
GCRT_INPUT="8:start,8.4:-,12:start,12.4:-,18:start,18.4:-,22:start,22.4:-,26:a,26.4:-,30:a,30.4:-,34:a,34.4:-,38:a,38.4:-,42:start,42.4:-,46:a,46.4:-,50:a,50.4:-,54:start,54.4:-,58:sup,62:-,64:a,64.4:-,68:a,68.4:-" \
"$out/build/lostkingdoms2-storage-capture" "$root/private/rom/game.rvz" "$cap" 75 2>&1 | tee "$cap/capture.log"
