#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
out="$root/private/portable-runtime"
cap="$root/private/captures/boot1"
saves="$root/private/captures/boot1-saves"
rm -rf "$cap" "$saves"
mkdir -p "$cap" "$saves"
LIBGL_ALWAYS_SOFTWARE=1 \
MESA_EXTENSION_OVERRIDE="-GL_EXT_shader_framebuffer_fetch -GL_ARM_shader_framebuffer_fetch" \
FB_VERIFY_TEXTURES=0 \
FB_RESIDENT_COPIES=1 \
FB_MERGE_PRIMITIVES=1 \
FB_CAPTURE_EVERY=30 \
GCRT_SAVES="$saves" \
GCRT_INPUT="5:start,6:start,10:start,14:start,18:a,22:a" \
"$out/build/lostkingdoms2-capture" "$root/private/rom/game.rvz" "$cap" 25 2>&1 | tee "$cap/capture.log"
