#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
out="$root/private/portable-runtime"
base="$root/private/ab-0.2.0"
rm -rf "$base"
mkdir -p "$base"

run_case() {
    local name="$1"
    local tracking="$2"
    local merge="$3"
    local cap="$base/$name"
    local saves="$base/$name-saves"
    local scache="$base/$name-shaders"
    mkdir -p "$cap" "$saves" "$scache"
    echo "=== Running A/B case: $name (tracking=$tracking merge=$merge) ==="
    LIBGL_ALWAYS_SOFTWARE=1 \
    MESA_EXTENSION_OVERRIDE="-GL_EXT_shader_framebuffer_fetch -GL_ARM_shader_framebuffer_fetch" \
    FB_VERIFY_TEXTURES=0 \
    FB_RESIDENT_COPIES=1 \
    FB_RAM_TRACKING="$tracking" \
    FB_MERGE_PRIMITIVES="$merge" \
    FB_SHADER_CACHE="$scache" \
    FB_CAPTURE_EVERY=120 \
    GCRT_SAVES="$saves" \
    GCRT_INPUT="8:start,8.4:-,12:start,12.4:-,18:start,18.4:-,22:start,22.4:-,26:a,26.4:-,30:a,30.4:-,34:a,34.4:-,38:a,38.4:-,42:start,42.4:-,46:a,46.4:-,50:a,50.4:-,54:start,54.4:-,58:sup,62:-,64:a,64.4:-,68:a,68.4:-" \
    "$out/build/lostkingdoms2-capture" "$root/private/rom/game.rvz" "$cap" 75 > "$cap/capture.log" 2>&1
    tail -n 12 "$cap/capture.log"
}

run_case "baseline_notrack_merge" 0 1
run_case "opt_track_merge" 1 1
run_case "opt_track_separate" 1 0
