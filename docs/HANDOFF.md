# Handoff: where the Lost Kingdoms II port stands (2026-11-30)

Read this first. Then read `AGENTS.md` (in `serenia/`), `gc-switch-porting-kit/AGENTS.md`, `docs/DEKO3D.md` and `docs/ESTADO.md`.
The user writes in Spanish: answer in Spanish, briefly.

## User rules (always)

- Don't restart WSL or Docker without permission.
- `research/` is not modified. Changes go through `prepare*.py`, which writes copies into `private/`.
- Every package is a new version. A released ZIP is never edited.
- Keep only the latest release. Offer to delete old ones and ask before deleting.
- Python: use `encoding="utf-8"` and `newline="\n"`. Write scripts with the editor, not bash heredocs: the bash tool mangles `\\n`.
- Don't disable draws to hide failures. Measure FPS on the console before claiming results.
- Commits:
  - `git -c user.name="Lost Kingdoms II Port" -c user.email="escobarbalandrangabriel.13@gmail.com" commit`
  - End the message with `Co-Authored-By: ...`.
  - Push to the private repo `bgabrielescobar/ltk2-nx`.

## Build and deploy (WSL Ubuntu-24.04 + devkitPro)

- Host and Switch builds:
  - Copy `tools/scripts-deko3d/build0829.sh` with the version replaced, or run:
  - `bash scripts/build-portable-host.sh && bash scripts/build-full-switch.sh`
  - Host tests: 20/20.
- Package: `python scripts/package-native.py`, then copy the ELF and map to `private/release/lostkingdoms2-native-X-symbols`.
- Deploy (USB MTP with DBI "Run MTP responder"):
  - Normal build: `scripts/deploy-switch.ps1 -Version 0.8.32`
  - deko3d build: `scripts/deploy-switch.ps1 -FromBuild -NroPath private\switch-runtime\lostkingdoms2-deko3d.nro -NroName lostkingdoms2-deko3d.nro [-ExtraDir private\deko3d-poc\pak -ExtraTarget deko3d -ForcePatch]`
  - Logs: `-PullLogs -NoUpload`. It only brings old archives. For recent sessions copy the last files from `switch/lostkingdoms2/logs/` over MTP (Shell.Application, as `tools/scripts-deko3d/pull_recent_logs.ps1` did).
  - Crash reports are in `atmosphere/crash_reports/`. Symbolize with `aarch64-none-elf-addr2line -e private/switch-runtime/build/lostkingdoms2-deko3d.elf <offset>`.

## Current state

- **Released and working (Mesa build):** 0.8.32 is installed on the console. 0.8.31 removed the ubershader option: it ran at about 16 FPS because the GPU couldn't keep up.
  - 0.8.32 saves every shader source to `switch/lostkingdoms2/shader-sources/` (`full-runtime/shader_dump.cpp` linked with `--wrap`).
  - 30 FPS stable. Shader prewarm takes about 5 s at start.
- **In development: deko3d** (goal: no shader stalls and an instant start). Plan and results are in `docs/DEKO3D.md`.
  - `full-runtime/dkgl/`: our own GLES 3.1 + EGL layer on deko3d, covering the 122 GL and 18 EGL calls the build uses. Files: `core` (memory, submission, EGL), `resources`, `program` (shaders.pak and uniform emulation), `draw`.
  - Second NRO `lostkingdoms2-deko3d.nro`, target `lostkingdoms2-deko3d_nro` in `switch-runtime/CMakeLists.txt`. It links `deko3dd` (debug) for diagnostics. Switch back to `deko3d` once it is stable.
  - Shaders are precompiled on the PC:
    - Script: `scripts/deko3d_shaders.py <census.glsl> <out> [more...]`.
    - Inputs: census for scales 1 to 3 (`shader-census` with `FB_EFB_SCALE`), host dump (`FB_DUMP_SHADERS`), and the console's `deko3d-missing/`.
    - Output: `shaders.pak` with 192 shaders, uploaded to `switch/lostkingdoms2/deko3d/`.
    - Rebuild with `tools/scripts-deko3d/pack4.sh`. It reads `private/deko3d-poc/{census-1,2,3.glsl,dump,missing}`.
  - Measured on the console:
    - Prewarm of 105 programs: **456 ms** (5.4 s with Mesa).
    - 30 FPS in the scenes it could show.
  - Problems already fixed:
    - Shaders missing from the pack (overlay shader minified on one line, EFB scale, YUV presentation).
    - Sampler cache keyed on padding bytes, which caused 1 FPS.
    - Missing mip levels (`level_ok`).
    - **GPU page fault**: loose uniform blocks were bound at 256 bytes but allocated smaller. The final fix in commit `30dd484` is uploaded and **NOT yet tested**.
  - Orientation: `DkDeviceFlags_OriginLowerLeft`, GL winding without inversion, and **no** FlipY at present (confirmed on the console). Check that the floor and the back of the character's head now draw.

## Next steps

1. Pull the logs from the last test (`runtime.log` and the latest files in `logs/`). Look for `dkgl: deko3d ... GPU page fault`, `last operations` and `missing precompiled shader`.
   - If a shader is missing: run `tools/scripts-deko3d/pull_missing.ps1`, then `pack4.sh`, then upload the pak.
   - If a fault remains: the 64-operation trace shows what preceded it. The `Address:` line is the bad address.
2. Have the user play 0.8.32 (Mesa) for a while to collect `shader-sources/`. Copy them to `private/deko3d-poc/missing/` (same `<stage>-<fnv1a64>.glsl` format) and rebuild the pak, so nothing is missing.
3. Compare images against Mesa: missing floor, the back of the head, EFB copies, depth blit at 2x (`dkgl` doesn't support scaled depth blits).
4. Performance: remove the conservative barriers (`DkBarrier_Full`/`Primitives` after copies and on every render-target switch), and go back to `deko3d` release.
5. Later: uam on the console for unknown shaders (as SwitchWakerHD does, MPL-2.0 reference; ask before downloading). Then the option and packaging.

## Reference

- deko3d POC: `tools/deko3d-poc/`. Its result: 106 shaders in 72 ms.
- Kit for other ports: `serenia/gc-switch-porting-kit/` (THP, ubershader with its console lesson, efb_scale, UI). Update it when deko3d works.

## Latest console result (after commit 30dd484)

- The **GPU page fault is gone**. The game loads everything and closes only after entering gameplay (4 closes in a session).
- New error in the logs (`switch/lostkingdoms2/logs/`, last 3 files): `Queue (0) entered error state` / **`GPU rejected command list`** (`info32: 32`), seen at `dkQueueFlush`/`dkFenceWait`.
- `last operations` before the error: normal frames (`draw_indexed` for the stage, EFB copies `target 624/7`, present `target 0`). In one session there were live EFB peeks (`EFB_PEEKS deferred_hits=111 live=3`) just before.
- Hypotheses to check, in order:
  1. Reuse of command memory (`add_command_memory` in `dkgl_core.cpp`): a chunk reused while the GPU still executes it, or a list spanning chunks. Try `kCmdChunk = 4 MiB` with no reuse (always new chunks) to confirm.
  2. The queue's `qm.commandMemorySize`/`flushThreshold` (4 MiB / 256 KiB) against very long lists. Try the defaults.
  3. Commands recorded inside `cbAddMem` or barriers at chunk boundaries.
  4. `glReadPixels`/`glFenceSync` → `flush()` called during recording (EFB peeks).
- Use the debug build (`deko3dd`): it logs `dkgl: deko3d <function> ...` and the trace.
- Commit after 98083ac: unread vertex attribute locations are now fixed attributes with a valid format. Zeroed entries with size 0 are illegal values; this is the main suspect for "GPU rejected command list". It's on the console, **untested**. If it still fails, go to hypothesis 1 (command memory).

## Console result after 2b4994b (vertex attribute fix) and next build

- It still crashes, with errors that **change every session**: `GPU rejected command list` (info32 32), `GPU method error [b197:7c8]` (info32 13) and `GPU page fault` Read at `0x0511740000` (info32 31; in the menu, after a single `draw 3 4 0 258` submission). Random errors point to a corrupted command stream, not to one bad draw.
- Main hypothesis: **GL calls from two threads.** The GL worker (`start_gl_worker`, disabled with `no-gl-worker.flag`) records on its thread. With Mesa, a stray call from another thread is a no-op because it has no current context. In dkgl, `ctx()`/`cmd()` are global, so such a call would record into the same `DkCmdBuf` at the same time.
- The new build (not yet uploaded, console disconnected) adds:
  - `check_thread` in `ctx()`/`cmd()`. It logs `dkgl: GL call from a thread without the context (caller text+0x...)`. Symbolize with addr2line + `0x...` on `lostkingdoms2-deko3d.elf`.
  - Per-thread `eglMakeCurrent`.
  - Image descriptor slots are reused only once their submission completes.
  - `dkgl: memblock <kind> gpu=0x... size=0x...` logged for every block, to locate page fault addresses.
  - The trace is dumped on the actual `entered error state`.
- If the log shows foreign calls: fix the caller, or serialize. If it shows none: test with `no-gl-worker.flag`, then go back to hypothesis 1 (command memory).
- **Result of d01a627:** no GL calls from other threads, so that hypothesis is ruled out. The page fault (Read) lands exactly at **the end of the second command chunk** (`memblock command gpu=0x511640000 size=0x100000` → fault at `0x511740000`), in 2 of 2 sessions. The GPU reads past the end of the command memory.
- Fix (next commit): `kCmdChunk` = 4 MiB, plus 64 KiB of zeroed guard after each chunk, plus `cmdchunk` in the trace. Uploaded, **untested**.

## ✅ deko3d now runs (commit 31d9dbc), 2026-11-30

- The cause of the closes was the **GPU command fetcher reading past the end of a command memory chunk**. Fixed with 64 KiB of zeroed guard after each chunk, and 4 MiB chunks.
- Console test, at 1x: a new game played for about 2.5 min. **No closes.** The user calls it "super fluido, mejor que los shaders".
  - 30 FPS in 46 of 56 two-second windows. The other 10 windows were at 27–28, with one at 24.5 and one at 17 while loading.
  - Two pauses of about 170 ms (PERF `seconds=2.17`, one audio underrun).
  - The on-screen counter sometimes dropped to 23.
- Next build (commit after 31d9dbc):
  - **3 swapchain images** (was 2). With 2 images, a frame slightly over 33 ms waits a whole vblank.
  - New `DKGL_PERF` line every 2 s: `max_frame_ms`, fence waits (`waits`/`wait_ms`/`max_wait_ms`), `ring_waits`, `acquire_ms`, `max_flush_ms`.
  - Read it beside the windows with a dip to see whether time goes to fences, the transient ring, acquire, or the CPU (renderer/guest).

## Second deko3d session with DKGL_PERF (new area) and 0.8.33

Logs: `runtime.log` from the current session is archived only at the next start. Use `tools/scripts-deko3d/pull_runtime_log.ps1`.

**Measured.** The dips came from the **CPU, not the GPU or dkgl's waits**:
- `waits` ≤ 20 ms per 2 s, `ring_waits=0`, `acquire` about 9 ms.
- In the heavy windows, `cpu0` 65–85 %, `cpu1/2` about 50 %, GX `busy_ms` 1300–1570 of 2000, GPU 0–50 %.

**deko3d against Mesa** (gameplay averages):

| | Mesa 0.8.32 | deko3d |
|---|---|---|
| cpu0 | ~40 % | 45–58 % |
| GX busy | ~600 ms | 915–1189 ms |
| `draw_api_ms` | 317 | 451 |
| GPU | ~50 % | ~30 % (many readings at 0) |
| RAM max | 375 MiB | 375 MiB |

So dkgl spends more CPU per draw. The GL worker is the bottleneck in heavy areas.

**0.8.33 (deko3d build, uploaded, untested):**
- Sampler key built from raw integers and float bits instead of `snprintf` per texture per draw.
- Bind cache per submission: shaders, UBO ranges and texture handles are not re-emitted when unchanged (`bind_epoch` is bumped at each flush).
- Menu:
  - the "Resolución de salida" row is removed; output is fixed at 720p and a saved 1080 reads back as 720;
  - "Mostrar FPS" and "Uso CPU/GPU/RAM" are merged into **"Rendimiento en pantalla"**: No / FPS / FPS + CPU/GPU/RAM;
  - the video menu has 8 rows;
  - the `test-extra-options` test passes.

**Next if CPU is still high:**
- cache the vertex input state (`emit_vertex_input` rebuilds and binds attributes and buffers on every draw);
- skip `emit_fixed_state` after `glUseProgram`, which sets `state_dirty` unnecessarily;
- move the loose uniforms to a single per-draw push (`dkCmdBufPushConstants`).

## 0.8.34 (deko3d build, built, not yet uploaded: the console's MTP did not expose the SD)

Builds on 0.8.33 (also untested on the console). Fewer CPU instructions per draw on the GL thread:
- `emit_fixed_state` compares a `FixedKey` with the last state bound in the submission. `glUseProgram`/`glEnable` no longer re-bind the five states. A render-target switch still forces them.
- `emit_vertex_input` builds the arrays on the stack. It re-binds attributes, buffer states and extents only when they change. Constant attributes reuse their transient upload while unchanged. The O(n²) "used" loop is now a bitmask.
- The index buffer is bound only when its address or format changes.
- All caches reset on each flush (`bind_epoch`), as `Bound` already did.
- Links **`deko3d` release** instead of `deko3dd`, which validated every call. Link `deko3dd` again for diagnostics.

To check on the console: deko3d build, `DKGL_PERF` and PERF in heavy areas. Compare `cpu0`, GX `busy_ms` and `draw_api_ms` with the table above (Mesa: ~40 %, ~600 ms, 317). Watch for visual regressions (states or vertex layout not re-bound). If something breaks, first test with `emitted_fixed`/`emitted_vertex` disabled.
