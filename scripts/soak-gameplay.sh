#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
out="$root/private/portable-runtime"
cap="$root/private/captures/soak1"
saves="$root/private/captures/soak1-saves"
scache="$root/private/shader-cache-seed"
rm -rf "$cap" "$saves" "$scache"
mkdir -p "$cap" "$saves" "$scache"

# Walk through intro -> title -> new game -> Stage 1 castle corridor -> summon all 4 cards (A/B/X/Y),
# walk forward into monsters/combat, open pause menu (Start), explore menus, return to gameplay, keep fighting.
LIBGL_ALWAYS_SOFTWARE=1 \
MESA_EXTENSION_OVERRIDE="-GL_EXT_shader_framebuffer_fetch -GL_ARM_shader_framebuffer_fetch" \
FB_VERIFY_TEXTURES=0 \
FB_RESIDENT_COPIES=1 \
FB_RAM_TRACKING=1 \
FB_MERGE_PRIMITIVES=1 \
FB_SHADER_CACHE="$scache" \
FB_CAPTURE_EVERY=120 \
GCRT_SAVES="$saves" \
GCRT_INPUT="8:start,8.4:-,12:start,12.4:-,18:start,18.4:-,22:start,22.4:-,26:a,26.4:-,30:a,30.4:-,34:a,34.4:-,38:a,38.4:-,42:start,42.4:-,46:a,46.4:-,50:a,50.4:-,54:start,54.4:-,58:sup,64:-,65:y,65.4:-,67:sup,72:-,73:x,73.4:-,75:sup,80:-,81:b,81.4:-,83:a,83.4:-,85:sup,92:-,93:start,93.4:-,96:down,96.3:-,98:a,98.4:-,101:b,101.4:-,103:b,103.4:-,105:sup,112:-,113:y,113.4:-,115:x,115.4:-,117:sup,124:-,125:l,125.4:-,127:r,127.4:-,129:sup,135:-" \
"$out/build/lostkingdoms2-storage-capture" "$root/private/rom/game.rvz" "$cap" 140 > "$cap/capture.log" 2>&1
tail -n 20 "$cap/capture.log"
echo "--- Saved files ---"
find "$saves" -type f -ls
echo "--- Seeded programs.list ---"
wc -l "$scache/programs.list"
