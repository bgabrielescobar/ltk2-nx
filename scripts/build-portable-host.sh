#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
python3 "$root/full-runtime/portable.py"
python3 "$root/full-runtime/prepare_gx.py"
python3 "$root/full-runtime/prepare_thp.py"
python3 "$root/full-runtime/prepare_hle.py"
python3 "$root/switch-runtime/fs/prepare.py"
python3 "$root/switch-runtime/prepare_card_writer.py"
out="$root/private/portable-runtime"
cmake -S "$root/full-runtime" -B "$out/build" -DFB_PORTABLE_MEMORY=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo > "$out/configure.log" 2>&1
cmake --build "$out/build" --target lostkingdoms2-headless lostkingdoms2-capture lostkingdoms2-storage-capture test-host-fiber test-portable-memory test-ram-tracking test-renderer-policy test-memory-coherence test-drawable-extent test-primitive-merge test-texture-lod test-merged-normal test-cpu-clock test-card-writer test-log-archive test-file-replace test-adapted-card test-fsr1 test-extra-options test-native-hle test-game-cheats test-audio-ring test-thp-decoder test-ubershader -j4 > "$out/build.log" 2>&1
ctest --test-dir "$out/build" --output-on-failure > "$out/tests.log" 2>&1
cat "$out/tests.log"
