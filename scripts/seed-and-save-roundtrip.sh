#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
out="$root/private/portable-runtime"
work="$root/private/validation-0.2.0"
saves="$work/saves"
scache="$work/shader-cache-nv120"
rm -rf "$work"
mkdir -p "$work/session1" "$work/session2" "$saves" "$scache"

# Session 1: Exact Switch NV120 extension profile (fetch_ext=0, fetch_arm=0, fetch_noncoherent=0).
# Boot -> Title -> New Game -> Castle 3D gameplay -> summon cards -> Pause Menu ->
# inspect DECK, STATUS, SYSTEM (attempt Save if present), ABORT -> World Map -> Save!
echo "=== Session 1: Switch-exact shader seed + menus + save attempt ==="
LIBGL_ALWAYS_SOFTWARE=1 \
MESA_EXTENSION_OVERRIDE="-GL_EXT_shader_framebuffer_fetch -GL_ARM_shader_framebuffer_fetch -GL_EXT_shader_framebuffer_fetch_non_coherent" \
FB_VERIFY_TEXTURES=0 \
FB_RESIDENT_COPIES=1 \
FB_RAM_TRACKING=1 \
FB_MERGE_PRIMITIVES=1 \
FB_SHADER_CACHE="$scache" \
FB_CAPTURE_EVERY=120 \
GCRT_SAVES="$saves" \
GCRT_INPUT="8:start,8.4:-,12:start,12.4:-,18:start,18.4:-,22:start,22.4:-,26:a,26.4:-,30:a,30.4:-,34:a,34.4:-,38:a,38.4:-,42:start,42.4:-,46:a,46.4:-,50:a,50.4:-,54:start,54.4:-,58:sup,62:-,63:a,63.4:-,65:b,65.4:-,67:x,67.4:-,69:y,69.4:-,72:start,72.4:-,74:a,74.4:-,76:b,76.4:-,78:right,78.3:-,80:a,80.4:-,82:b,82.4:-,84:right,84.3:-,86:a,86.4:-,88:b,88.4:-,90:right,90.3:-,92:a,92.4:-,94:left,94.3:-,96:a,96.4:-,102:start,102.4:-,106:a,106.4:-,110:a,110.4:-,114:a,114.4:-,118:a,118.4:-" \
"$out/build/lostkingdoms2-storage-capture" "$root/private/rom/game.rvz" "$work/session1" 122 > "$work/session1/capture.log" 2>&1
tail -n 15 "$work/session1/capture.log"
echo "--- Saved files after Session 1 ---"
find "$saves" -type f -ls
echo "--- NV120-exact programs.list ---"
wc -l "$scache/programs.list"

# Session 2: Verify pre-boot shader pool (FB_PROGRAM_PREWARM) on the EXACT same NV120 extension profile!
echo "=== Session 2: Verify SHADER_PREWARM pool hits (without binary cache) ==="
LIBGL_ALWAYS_SOFTWARE=1 \
MESA_EXTENSION_OVERRIDE="-GL_EXT_shader_framebuffer_fetch -GL_ARM_shader_framebuffer_fetch -GL_EXT_shader_framebuffer_fetch_non_coherent" \
FB_VERIFY_TEXTURES=0 \
FB_RESIDENT_COPIES=1 \
FB_RAM_TRACKING=1 \
FB_MERGE_PRIMITIVES=1 \
FB_PROGRAM_PREWARM="$scache/programs.list" \
FB_CAPTURE_EVERY=240 \
GCRT_SAVES="$saves" \
GCRT_INPUT="8:start,8.4:-,12:start,12.4:-,18:start,18.4:-,22:start,22.4:-,26:a,26.4:-,30:a,30.4:-,34:a,34.4:-,38:a,38.4:-,42:start,42.4:-,46:a,46.4:-,50:a,50.4:-,54:start,54.4:-,58:sup,62:-,64:a,64.4:-" \
"$out/build/lostkingdoms2-storage-capture" "$root/private/rom/game.rvz" "$work/session2" 70 > "$work/session2/capture.log" 2>&1
grep -E "Renderer:|SHADER_PREWARM|POOL_METRICS|SAVE_FILE|CAPTURE_END" "$work/session2/capture.log" | tail -n 15
