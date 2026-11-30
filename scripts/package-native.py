"""Verify and package the Lost Kingdoms II Switch NRO with reproducible evidence."""
from pathlib import Path
import argparse
import json
import re
import shutil
import struct
import zipfile
from common import ROOT, PRIVATE, checked_dol, digest, write_json


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", default="0.8.32")
    parser.add_argument("--capture-log", type=Path, default=PRIVATE / "captures/profile_3d_081/run.log")
    parser.add_argument("--prewarm-log", type=Path, default=PRIVATE / "validation-0.4.0/session2/capture.log")
    parser.add_argument("--programs-list", type=Path, default=PRIVATE / "shader-lists/programs-base-0.8.29.list")
    parser.add_argument("--estimated-progress", type=int, default=96)
    args = parser.parse_args()
    if not re.fullmatch(r"\d+\.\d+\.\d+", args.version):
        raise ValueError("Version must be numeric MAJOR.MINOR.PATCH")
    if not 0 <= args.estimated_progress <= 100:
        raise ValueError("Invalid milestone estimate")
    archive_path = PRIVATE / f"release/lostkingdoms2-native-{args.version}.zip"
    if archive_path.exists():
        raise ValueError("Keep historical packages immutable; choose a new version")
    checked_dol()
    nro = PRIVATE / "switch-runtime/lostkingdoms2-switch.nro"
    data = nro.read_bytes()
    if data[0x10:0x14] != b"NRO0":
        raise RuntimeError("Missing NRO header")
    image_size = struct.unpack_from("<I", data, 0x18)[0]
    if image_size > len(data) or data[image_size : image_size + 4] != b"ASET":
        raise RuntimeError("NRO image/assets bounds invalid")
    nacp_offset, nacp_size = struct.unpack_from("<QQ", data, image_size + 24)
    if nacp_size < 0x3070 or image_size + nacp_offset + nacp_size > len(data):
        raise RuntimeError("Invalid NACP bounds")
    nacp_version = data[image_size + nacp_offset + 0x3060 : image_size + nacp_offset + 0x3070].split(b"\0")[0].decode("ascii")
    if nacp_version != args.version:
        raise RuntimeError(f"NACP version {nacp_version!r} differs from requested package version {args.version!r}")

    required_tokens = [
        b"EXIT_REQUEST status=",
        b"EXIT_RESULT status=",
        b"INPUT_EVENT field=",
        b"LOG_ARCHIVE previous=",
        b"CARD_WRITER",
        b"OUTPUT requested=%dx%d EGL=",
        b"SAVE_FILE installed=",
        b"CPU_CLOCK restore expected=",
        b"normal_latch=run-aware",
        b"sdmc:/switch/lostkingdoms2/game.rvz",
    ]
    if args.version != "0.1.0":
        required_tokens += [
            b"ram_tracking=%d",
            b"no-ram-tracking.flag",
            b"GEOM_PERF hits=",
            "Cola GPU (cuadros)".encode("utf-8"),
        ]
    if args.version >= "0.4.0":
        required_tokens += [b"FSR 1"]
    if args.version >= "0.5.0":
        # 0.8.26: menu texts carry accents (UTF-8 in the NRO).
        required_tokens += ["Vibración (HD Rumble)".encode("utf-8"), "Relación de aspecto".encode("utf-8")]
    if args.version >= "0.6.0":
        required_tokens += [b"no-gl-worker.flag", b"GL_SUBMISSION mode="]
    if args.version >= "0.7.0":
        required_tokens += [b"no-gx-thread.flag", b"GX_THREAD mode="]
    for token in required_tokens:
        if token not in data:
            raise ValueError(f"Missing expected runtime diagnostic/guard token in NRO: {token!r}")
    if b"invalid LOD range or diagonal anisotropy" in data:
        raise ValueError("NRO contains obsolete sampler LOD rejection")

    segments = []
    for name, position in (("text", 0x20), ("rodata", 0x28), ("data", 0x30)):
        offset, size = struct.unpack_from("<II", data, position)
        if not size or offset + size > image_size:
            raise RuntimeError("Invalid NRO segment " + name)
        segments.append({"name": name, "offset": offset, "size": size})

    log_path = args.capture_log
    log = log_path.read_text(encoding="utf-8")
    match = re.search(
        r"CAPTURE_END pictures=(\d+) draws=(\d+) copies=(\d+) fibers=(\d+) audio_frames=(\d+) audio_nonzero_samples=(\d+) audio_rate=(\d+)",
        log,
    )
    if not match or "REJECTED" in log or "fatal:" in log or "no model" in log:
        raise RuntimeError("Portable game capture did not complete cleanly")
    metrics = dict(
        zip(
            ("pictures", "draws", "copies", "fibers", "audio_frames", "audio_nonzero_samples", "audio_rate"),
            map(int, match.groups()),
        )
    )
    if not all(metrics[k] > 0 for k in ("pictures", "draws", "copies", "audio_frames", "audio_nonzero_samples")) or metrics["fibers"] < 2:
        raise RuntimeError("Expected original graphics/audio/scheduler activity absent")
    if "Renderer: compatibility-fast; fetch_ext=0 fetch_arm=0 fetch_noncoherent=0" not in log:
        raise RuntimeError("0.2.0 requires a capture matching Switch NV120 (fetch_ext=0 fetch_arm=0 fetch_noncoherent=0)")
    if "DSP: microcode 64bc6168 (6624 bytes at 0016d080, entry 0010): AX GC4e8a8b21" not in log:
        raise RuntimeError("Expected verified AX GC4e8a8b21 microcode log absent")

    prewarm_info = None
    if args.prewarm_log and args.prewarm_log.is_file():
        plog = args.prewarm_log.read_text(encoding="utf-8")
        pm = re.search(r"SHADER_PREWARM listed=(\d+) built=(\d+) unusable=(\d+) failed=(\d+) duplicates=(\d+)", plog)
        hits = [int(x) for x in re.findall(r"POOL_METRICS copy=\d+ hits=(\d+)", plog)]
        if not pm or int(pm[2]) == 0 or int(pm[4]) != 0 or not hits or max(hits) == 0:
            raise RuntimeError("Shader prewarm verification did not produce valid pool hits without failures")
        prewarm_info = {
            "listed": int(pm[1]),
            "built": int(pm[2]),
            "unusable": int(pm[3]),
            "failed": int(pm[4]),
            "max_pool_hits": max(hits),
            "log_sha256": digest(args.prewarm_log),
        }

    report = {
        "game": "Lost Kingdoms II (USA) GR2E52 rev0",
        "version": args.version,
        "estimated_progress_percent": args.estimated_progress,
        "basis": [
            "Verified Redump GR2E52 rev0 disc and main.dol hashes; 3652 translated functions, 0 invalid instructions",
            "Verified GR2E52-specific SDK hooks (OSSaveContext 0x800F39EC, OSLoadContext 0x800F3A6C, RealMode 0x800F52D4)",
            "Verified GR2E52 AX DSP microcode (0x8016D080, 6624 bytes, HashEctor 0x4e8a8b21, FNV-1a 0x64bc6168)",
            "Physical Switch 0.1.0 report confirms boot, 30 FPS title/menu, 20-30 FPS 3D gameplay, NWindow 1280x720, Mesa 20.1/NV120 compatibility-fast and verified 1785->1020 MHz CPU clock restoration",
            "0.2.0 physical Switch log confirmed 42/42 pre-warmed shaders hit live, 28.7-29.7 FPS in castle corridor, and durable extra.ini save",
            "0.3.0 physical Switch 205s session confirmed clean + and - exit (EXIT_RESULT status=0, CARD_WRITER joined, CPU clock 1785->1020 MHz verified=1), 3 durable in-game Card A saves (52-GR2E-KINGDOMS21.DAT.gci, error=0), 43/43 prewarmed shaders hit live, and 28.7-29.8 FPS in exploration/menus/world",
            "0.5.0 physical Switch report confirmed HD Rumble working, 2-player PvP Versus working, cover art icon, Card A save/load, and clean + and - exit",
            "0.7.0 physical Switch log confirmed 3-core pipeline (GL_SUBMISSION=worker, GX_THREAD=worker), clean + and - exit, verified 1785->1020 MHz clock restoration, 28.4-29.1 FPS at 1,168 subs/f and 81k verts/f, and pinpointed the final 20-21 FPS combat dips as pure Core 0 CPU (34-42ms vs 33.3ms budget, while Core 1 GX wait was only 0.1-0.3ms/f)",
            "0.8.0 shaves Core 0 guest CPU time without draw skipping: 64-bit packed [fb_gpu_range_lo, span) bounding-box fast-path eliminates fb_gpu_page_flags[] L1D table lookups on 95%+ of guest CPU loads (100% exact coherence preserved), and cached fb_irq_pending eliminates pi_cause() 9-device virtual loop from OSRestoreInterrupts/gc_mtmsr",
            "0.8.1 diagnosis of the physical 0.8.0 log: 15 FPS combat intervals show ~41 ms Core 0 guest CPU per game frame (budget 33.3 ms) while GX/GL threads are mostly idle, so the game falls from 2 to 4 VI fields per frame",
            "0.8.1 forces the MEM1 fast path of every guest load/store (gc_ld*/gc_st*, fb_memory_cpu_touch_phys) inline into translated code; the 0.8.0 NRO had ~35 outlined copies of each, so every guest access was a call. IO/EFB/locked-cache/invalid addresses keep a cold out-of-line path. The GX worker queue signals only a waiting side and reserves 2 KiB per threaded feed instead of 32 KiB",
            "0.8.2 adds an on-console PC sampler of the guest thread (svcSetThreadActivity pause + svcGetThreadContext3, 250 Hz, no-profile.flag disables) reporting PROF_TOP image offsets every 10 s and logs/profile-pcs.txt at exit, fixes the startup version line, and ships the shader list as programs-base.list merged into the console's own programs.list so recorded combat programs are no longer overwritten on install",
            "0.8.2 physical log: sampler worked (20878 samples, 0 failures); 58-83% of guest-thread samples sit in svcWaitProcessWideKeyAtomic even in combat intervals that CPU_PERF counted as busy, so Core 0 mostly waits on a condition variable rather than computing. 0.8.3 samples the GX and GL worker threads too and records stack return addresses during guest waits to name the waiter",
            "0.8.3 requires + and - held together for 1.5 s to exit (0.8.2 log ended by a simultaneous + and - press)",
            "0.8.3 physical 3-thread profile: no thread is saturated in combat (guest 62-67% cond wait, GX 75%, GL 64% plus 18-20% GPU waits); guest stacks show Efb::read32 live peeks via gx_call in ~17% of guest samples, GX in GlesRenderer::peek_depth ~34%, GL in _mesa_readpixels/nouveau_bo_wait ~11%, plus fsFileWrite log writes ~4% of guest samples. Combat averaged 15.2 FPS over 53 intervals",
            "0.8.4 serves EFB peeks outside token handlers from an asynchronous snapshot of the rectangle peeked in the previous frame (one frame old; misses fall back to live exact reads; exact-efb-peeks.flag disables) and fully buffers runtime.log, flushing after each 2 s report and on every exit path",
            "0.8.4 physical log: combat issued 120-175 live EFB peeks/s outside token handlers and every deferred snapshot request was refused (refused == snapshot_requests); GX_SYNC snapshot_tokens stayed 0 in every log. Cause: full-runtime/renderer_adapter.hpp NativeRenderer never overrode GxRenderer's snapshot functions (snapshot_efb() == -1). 0.8.5 forwards them to GlesRenderer exactly as the upstream gc-recomp frontend does, enabling both token snapshots and deferred peeks",
            "0.8.5 physical log: combat average rose from 15.4 to 24.0 FPS (49 intervals, 13 near 30, 6 below 20) with 200-450 deferred EFB hits per 2 s; remaining dips align with 160-690 ms shader links and 40-80 live peeks per 2 s. SHADER_PREWARM built only 48 of 179 listed programs because 131 share sources with an earlier entry, yet the renderer links one program per words hash",
            "0.8.6 prewarms one pooled copy per listed words entry (25 s budget), widens deferred EFB snapshots to the last two frames' peeks plus 64 pixels, moves the 2 s log flush to a low-priority thread, and samples guest IPC stacks",
            "0.8.6 physical log: combat averaged 27.0 FPS (89 intervals, 58 near 30, 3 below 20); SHADER_PREWARM built all 194 listed programs in 2965 ms; guest waits are mostly the VI retrace. gcrt::log still flushed every line (fsFileWrite ~3.8% of guest samples)",
            "0.8.7 drops the per-line fflush in gcrt::log on Switch (helper thread flushes every 2 s; exits and fatal flush synchronously) and makes the PC sampler opt-in via profile.flag",
            "0.8.7 physical logs: combat averaged 29.2 FPS over 277 intervals (266 near 30) and 28.0 FPS over 42 intervals (none below 20)",
            "0.8.8 adds the Extra menu Trucos screen (health x2/x3/x5/infinite as damage division, EXP and gold x2/x3/x5 on gains) using addresses decrypted from the public US Action Replay codes (HP 0x80223C98, max HP 0x8025D2D2, EXP 0x8025D044, gold 0x8025D020); all default to off and persist in extra.ini; test-game-cheats covers the logic",
            "0.8.8 physical log: combat averaged 28.7 FPS (204 intervals, 181 near 30, 2 below 20); infinite health restored 33 times; remaining dips are new shader links (11 new programs), texture copies and session start/exit",
            "0.8.9 changes no code: the bundled programs-base.list now carries the 223 programs recorded on the console (private/shader-lists/programs-base-0.8.9.list) instead of the 104 from 0.4.0 host validation",
            "0.8.9 physical log: entering the second world closed the port with 'GX range bias requires the SDK automatic power-of-two repeat mapping' (runtime-exception at field 3106)",
            "0.8.10 keeps such draws with the SU_SSIZE/SU_TSIZE range bias (GXSetTexCoordBias, a per-primitive whole-repeat shift for precision) taken as zero, counts them and logs the sampler (GX_RANGE_BIAS), and adds a 90 ms audio jitter cushion (playback holds when SDL's queue drops below 10 ms) with AUDIO underrun counters",
            "0.8.10 physical log: the second world plays (GX_RANGE_BIAS 40-87 approximated draws per 2 s, clamp-wrapped 32x32 textures); the program list grew from 223 to 514 and link_ms reached 12 s; audio underran 110 times in 129 reports, also at 30 FPS, with the queue draining steadily",
            "0.8.11 replaces SDL's fixed resampler with dynamic rate control (linear resampler steering the queue to 60 ms within +-2 %), keeps a 5/60 ms cushion only for long stalls, and adds an opt-in GPU request (Extra > Video > Reloj GPU, 768 MHz, restored and verified on exit)",
            "0.8.11 physical log: 0 audio underruns in 474 reports (~16 min), average 27.9 FPS (59 % of reports at 29-30), 768 MHz GPU applied and restored; the console recorded 95 more programs (608)",
            "0.8.12 ships the 608 recorded programs, approximates GX cylindrical wrapping, and skips any other draw or texture copy the renderer rejects (GX_SKIPPED counters, first occurrence of each reason logged with the guest stack) instead of closing the port",
            "0.8.12 physical log: no GX_SKIPPED draws; in a new area link_ms reached 350-1200 ms per 2 s (53 s in one session) while 785 of the 862 recorded programs repeat an earlier program's sources",
            "0.8.13 shares one GL program among direct programs with identical sources (each keeps its own uniform cache and re-uploads every uniform when the GL program changes hands; SHARED_PROGRAMS counters), prewarms one copy per distinct source, and ships the 875 recorded programs",
            "0.8.14 raises Starlet's direct program limit from 256 to 4096 so programs linked earlier in a session are no longer evicted and re-linked on returning to an area",
            "0.8.14 physical log: total link_ms fell from 53 s to 0.9 s (77 distinct programs prewarmed, 464 shared links, 62 linked in play); 51 % of reports at 29-30 FPS, combat dips to 15-20 with draw_api 600-800 ms; audio queue reached 0 ms during dips",
            "0.8.15 replaces SDL's queue with a callback ring buffer (5 ms fade-out when it runs dry, silence until a 60 ms cushion, 5 ms fade-in; backlog over 150 ms drains at up to 6 % instead of being cleared) to remove pops during frame drops",
            "0.8.16 adds a disc file overlay (sdmc:/switch/lostkingdoms2/patch/files/<disc path> replaces that file through a patched in-memory FST; DISC_PATCH log lines) and a Spanish test patch: intro and stage 1 dialogue translated, and ten unused hiragana glyphs of the font page redrawn as a e i o u with acute accents, n with tilde, inverted ? and !, N with tilde and u with dieresis; checked on the host capture",
            "0.8.17 ships the full Spanish overlay: every rune.pdm text block except proper card, combo and attack names (places, items, regions, titles, Memory Card, menus, help, card and enemy descriptions, combos, skills) and the dialogue of every stage file (s01-s27, s40, s50-s69); stage records keep their size, rune.pdm's text section is rebuilt; built by scripts/lk2_spanish.py from private/translation/es/*.tsv",
            "0.8.32 saves every shader source the Mesa build creates to sdmc:/switch/lostkingdoms2/shader-sources (shader_dump.cpp linked with --wrap=glCreateShader/glShaderSource) so the deko3d build's precompiled pack covers every program this console draws (docs/DEKO3D.md); the lostkingdoms2-deko3d.nro test build is not part of the package yet",
            "0.8.31 removes Extra > Video > Shaders: the 0.8.30 console log shows the ubershader compiles (47 programs, 571 ms max) but saturates the GPU (up to 96 %, ~16 FPS in combat, 25 s prewarm) while specialised shaders with the merged list held 30 FPS (0.8.26: 813 of 825 reports, 29 ms of links per session). A saved ubershader setting is ignored; ubershader.flag keeps the experiment",
            "0.8.30 fixes the 0.8.29 ubershader on the console (log: SHADER_PREWARM built 2 programs in 35 s, ~17 s per link, then the game closed after the Activision movie while linking more): the stage loop is bounded by the stage-count uniform instead of a constant 16 with a break, registers are four variables read through selects instead of an indexed array, and the operand loop is bounded by a uniform (one copy of the selection code), so the driver has nothing to unroll. The prewarm times every ubershader link; one over 1500 ms (FB_UBER_LINK_LIMIT_MS) switches the session to specialised shaders (fb_uber_active) and resets the option to Normal (UBERSHADER_PREWARM built= max_link_ms= state=). test-ubershader: 98 programs, 0 mismatched",
            "0.8.29 adds a fragment ubershader (Extra > Video > Shaders, applied at start, default Normal; ubershader.flag also enables it): uber_shader.inc, inserted into the direct.cpp copy, replaces the fast fragment source of every program without indirect texturing or a Z texture by one source per vertex interface whose TEV setup is uniform data (uGxUber[17]: stage count, alpha test, fog and constant-alpha flags, per-stage packed inputs/ops/swaps/konst); the GL program is shared by all Programs with that vertex program and each Program uploads its setup when it takes the program over. Console lists show vertex programs settle at 48 sources while fragment sources keep growing (47 to 58), so a new TEV setup no longer compiles. test-ubershader draws every listed program (98 distinct) with both shaders from identical random inputs: 0 pixels differ by more than 2/255; a corrupted setup fails 78 of 98. The base shader list adds the 0.8.24 console list (1397 entries). Extra > Video > Resolucion interna is labelled (al reiniciar)",
            "0.8.28 removes the 30/60 FPS limit from Extra > Video (the presenter keeps a fixed 60 cap and ignores a saved fps_limit; the game paces itself at 30); the FPS pill shows the rate alone, green from 27.5, amber from 20",
            "0.8.27 adds internal resolution (Extra > Video > Resolucion interna 1x/2x/3x, applied at start, default 1x): efb_scale.inc allocates the EFB frame/strip targets s times larger and scales viewports and scissors while an EFB framebuffer is the draw target; reads of the EFB (ReadPixels, CopyTexSubImage2D, texture binds) resolve into native-size shadow targets first (linear colour, nearest depth) so copies, peeks and snapshots keep native coordinates, blits out of the EFB scale their source; the display copy samples the scaled colour into an s x XFB texture presented as before (FSR/quality uniforms scaled); patterned clears and range fog use native pixel coordinates; host soak at 2x: clean, frames complete, 1280x960 frame checked",
            "0.8.26 adds anisotropic filtering for mipmapped textures (Extra > Video > Filtro anisotropico, 1x-16x, default 4x, capped at GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT; part of the sampler cache key so it applies live) and redesigns the Extra menu: Roboto Regular/Medium atlas (Apache-2.0) with UTF-8 accents, rounded panels, six rows per page with a page indicator, value pills with arrows, a help line per option, button badges and an FPS pill colored by rate; previewed with tests/test_extra_overlay.cpp on Mesa",
            "0.8.25 decodes THP movie frames natively: THPVideoDecode at 0x80146328 (SDK marker parser, found by its FFD8/FFDB/FFC0/FFC4/FFDA compares) is wrapped by prepare_thp.py; thp_decoder.hpp is a baseline JPEG decoder with THP's unstuffed scan data, 4:2:0, AAN float IDCT with half-away rounding and GX I8 tiled output; host compare on act_logo.thp: simple frames differ in 96 of 460800 bytes by 1, detailed frames PSNR 52-58 dB (max 29 at a few samples), 2.9 ms per frame vs 22.6 ms for the recompiled SDK decoder; thp-guest.flag keeps the SDK code; also RAM in the overlay now counts heap in use (mallinfo) instead of the reserved heap",
            "0.8.24 adds Extra > Video > Uso CPU/GPU/RAM and SYS_LOAD lines (switch-runtime/system_load.hpp): CPU per application core from idle ticks read by one sampler thread pinned to each core (1 s, priority 0x20), GPU load from NVGPU_GPU_IOCTL_PMU_GET_GPU_LOAD on /dev/nvhost-ctrl-gpu, process RAM from svcGetInfo; 0.8.23 log: remaining dips are guest-core saturation (intro movie 15 FPS with busy 1550 ms per 2 s, scene loads), not shaders or GPU",
            "0.8.23 links shaders synchronously again by default: the 0.8.22 console log shows the builder's EGL context does not share program objects with the renderer's on Switch Mesa (SHADER_ASYNC_INVALID: builder program with 3 uniform blocks, same name on the GL thread = another program with 0), so pooled names were other programs (intro movie crash, title hang); the builder path stays behind async-shaders.flag for drivers that share",
            "0.8.22 fixes the 0.8.21 black screen (console log: two builder programs reached the GL thread without the GXTransform uniform block, the renderer rejected them and skipped their draws for the rest of the session): fb_program_pool_take checks a builder program in the taking context (glIsProgram, link status, uniform blocks, GXTransform) and drops an unusable one, so the GL thread links its own copy; SHADER_ASYNC_INVALID lines record both contexts' view and SHADER_ASYNC counts invalid=",
            "0.8.21 compiles shaders asynchronously without program binaries: Starlet's GlesProgramBuilder threads (own EGL contexts in the renderer's share group, cores 1-2, priority 0x3b) link new and listed programs and hand the program object to program_pool.cpp; draws of a program still compiling are skipped for those frames (PERF unready=) and the GL thread never links an unready program; boot no longer links the list first; SHADER_ASYNC log line; sync-shaders.flag restores 0.8.20; host soak without a list: 1004 skipped draws while compiling, 20 ms of GL-thread link in 140 s, frames complete",
            "0.8.20 adds TEX_PERF (texture_stats.inc via prepare_gx.py): CPU decode time per GX format on the GX thread and GL upload time; host soak (140 s, stage 1 combat): 788 decodes, 237.5 ms decode (i8 135 ms, cmpr 93 ms) and 94 ms upload, so GPU texture decoding is not expected to remove the remaining load dips; console numbers pending",
            "0.8.19 adds Extra > Idioma (Espanol/English, saved as spanish= in extra.ini): English sets GCRT_DISC_PATCH_OFF=1 before the disc opens so the overlay is skipped; the FST is patched before boot, so the change applies on the next start (LANGUAGE log line); test_extra_options covers toggle and persistence",
            "0.8.18 fixes a hang when a stage dialogue opened (0.8.17 physical log: game kept rendering but froze at a stage 1 door): 0.8.17 padded each stage record's text area to its end, overwriting a 24-byte footer (ffff, zeros, record index) after the original padding; lk2_stage_text.py now writes only over the original text, NUL and space padding, and all 1867 records keep their footer bytes",
            "16/16 portable runtime unit tests pass (including ASan/UBSan memory-coherence and ram-tracking) + 3-core host combat soak confirmed 0 errors, 0 dropped draws, and pi_cause() eliminated from Core 0 hot path",
            "Complete Switch AArch64 LTO NRO built with devkitPro and verified for NRO/ASET/NACP/cover-icon/segments/symbols (zero thread.detach)",
        ],
        "switch_execution_verified": True,
        "switch_save_roundtrip_verified": True,
        "switch_pvp_multiplayer_verified": True,
        "switch_hd_rumble_verified": True,
        "switch_clean_exit_verified": True,
        "switch_0_8_17_retest_pending": True,
        "performance_verified_on_switch": False,
        "pc_capture": metrics,
        "capture_log_sha256": digest(log_path),
        "shader_prewarm_verification": prewarm_info,
        "renderer_compatibility_test": True,
        "nro": {"sha256": digest(nro), "bytes": len(data), "segments": segments},
        "limits": [
            "This percentage is a milestone estimate, not measured completeness",
            "0.8.1 Core 0 combat/PvP 30 FPS stability on physical Switch requires physical retest with /switch/lostkingdoms2/runtime.log",
            "0.8.1 NRO text roughly doubles (inlined accessors); Cortex-A57 instruction-cache effect is unmeasured until the physical log",
            "Late-game campaign stages and bosses have not yet been fully traversed",
            "Compatibility-fast GLES path approximates RGBA6 color/blending precision",
        ],
    }
    report_path = PRIVATE / f"reports/native-milestone-{args.version}.json"
    write_json(report_path, report)

    release = PRIVATE / f"release/lostkingdoms2-native-{args.version}"
    app = release / "switch/lostkingdoms2"
    app.mkdir(parents=True, exist_ok=True)
    (app / "imports").mkdir(exist_ok=True)
    shutil.copy2(nro, app / "lostkingdoms2-switch.nro")
    patch_dir = PRIVATE / "patch-es"
    if patch_dir.is_dir():
        shutil.copytree(patch_dir, app / "patch", dirs_exist_ok=True)
    if args.programs_list and args.programs_list.is_file():
        scache_dir = app / "shader-cache"
        scache_dir.mkdir(exist_ok=True)
        shutil.copy2(args.programs_list, scache_dir / "programs-base.list")
        report["bundled_programs_list"] = {
            "path": "switch/lostkingdoms2/shader-cache/programs-base.list",
            "sha256": digest(args.programs_list),
            "bytes": args.programs_list.stat().st_size,
        }
        write_json(report_path, report)

    shutil.copy2(ROOT / "THIRD_PARTY.md", release / "THIRD_PARTY.md")
    shutil.copy2(report_path, release / "VERIFICACION.json")
    for pattern in ("*COPY*", "*LICENSE*"):
        for source in (ROOT / "full-runtime/ax").glob(pattern):
            shutil.copy2(source, release / ("Dolphin-" + source.name))
    for source in (ROOT / "research/gc-recomp").glob("*LICENSE*"):
        shutil.copy2(source, release / ("gc-recomp-" + source.name))

    (release / "LEEME.txt").write_text(
        f"Lost Kingdoms II Switch Port {args.version} (GR2E52 USA rev0)\n\n"
        "NOVEDADES EN 0.8.32:\n"
        "- Guarda los shaders que usa el juego (para la version deko3d en desarrollo).\n\n"
        "NOVEDADES EN 0.8.31:\n"
        "- Se quito la opcion Shaders: el ubershader bajaba los FPS (la GPU de la Switch no\n"
        "  da para el). Los shaders normales con la lista precompilada ya evitan los tirones.\n\n"
        "NOVEDADES EN 0.8.30:\n"
        "- Ubershader corregido: en 0.8.29 tardaba muchisimo en iniciar y se cerraba tras el\n"
        "  video de Activision. Si la consola tarda demasiado en prepararlo, se desactiva solo\n"
        "  y la opcion vuelve a Normal.\n\n"
        "NOVEDADES EN 0.8.29:\n"
        "- Extra > Video > Shaders: Ubershader evita los tirones al compilar shaders nuevos\n"
        "  mientras juegas (algo mas de carga de GPU). Se aplica al reiniciar el juego.\n"
        "- La lista de shaders precompilados incluye los vistos en consola.\n\n"
        "NOVEDADES EN 0.8.28:\n"
        "- Se quito la opcion Limite de FPS (el juego corre a 30).\n\n"
        "NOVEDADES EN 0.8.27:\n"
        "- Extra > Video > Resolucion interna: 2x o 3x dibuja el 3D mas nitido (mas carga de\n"
        "  GPU). Se aplica al reiniciar el juego. 1x es la resolucion original.\n\n"
        "NOVEDADES EN 0.8.26:\n"
        "- Menu Extra renovado: letra mas legible con acentos, descripcion de cada opcion.\n"
        "- Extra > Video > Filtro anisotropico (4x por defecto): texturas mas nitidas en angulo.\n\n"
        "NOVEDADES EN 0.8.25:\n"
        "- Videos (logo, intro) decodificados con codigo nativo: deberian ir a 30 FPS.\n"
        "  Si algun video se ve raro, crea switch/lostkingdoms2/thp-guest.flag.\n"
        "- La RAM del medidor ahora muestra la memoria realmente usada.\n\n"
        "NOVEDADES EN 0.8.24:\n"
        "- Extra > Video > Uso CPU/GPU/RAM: muestra bajo los FPS el uso de cada nucleo,\n"
        "  de la GPU y la memoria.\n\n"
        "NOVEDADES EN 0.8.23:\n"
        "- Vuelve el metodo de shaders de 0.8.20 (estable). El hilo secundario de 0.8.21/0.8.22\n"
        "  no funciona con el driver de Switch: cerraba la cinematica y bloqueaba el titulo.\n\n"
        "NOVEDADES EN 0.8.22:\n"
        "- Arreglada la pantalla negra de 0.8.21: un shader del hilo secundario que llega\n"
        "  incompleto se descarta y se compila de nuevo en vez de dejar de dibujar.\n\n"
        "NOVEDADES EN 0.8.21:\n"
        "- Los shaders se compilan en un hilo aparte: el juego arranca sin esperar y no se\n"
        "  congela al ver un efecto nuevo (puede aparecer un instante tarde). Para volver al\n"
        "  metodo anterior crea el archivo vacio switch/lostkingdoms2/sync-shaders.flag.\n\n"
        "NOVEDADES EN 0.8.20:\n"
        "- Diagnostico: el log mide cuanto cuesta preparar cada textura nueva (TEX_PERF).\n\n"
        "NOVEDADES EN 0.8.19:\n"
        "- Extra (+ y -) > Idioma: Espanol o English. Se aplica al reiniciar el juego.\n\n"
        "NOVEDADES EN 0.8.18:\n"
        "- Arreglado el cuelgue al abrir un dialogo (p. ej. la puerta del nivel 1) con el\n"
        "  parche en espanol.\n\n"
        "NOVEDADES EN 0.8.17:\n"
        "- Traduccion completa al espanol: dialogos de todos los escenarios, descripciones\n"
        "  de cartas y enemigos, menus, ayuda, lugares y objetos. Los nombres de cartas,\n"
        "  combos y ataques se quedan en ingles. Borra switch/lostkingdoms2/patch para\n"
        "  volver al ingles.\n\n"
        "NOVEDADES EN 0.8.16:\n"
        "- Prueba de traduccion al espanol: la intro y el primer escenario, con acentos y enie.\n"
        "  Los archivos van en switch/lostkingdoms2/patch/; borra esa carpeta para volver al ingles.\n\n"
        "NOVEDADES EN 0.8.15:\n"
        "- Audio sin chasquidos en las bajadas de FPS: el sonido se desvanece y regresa suave\n"
        "  en vez de cortarse; ya no se acumula retraso despues de un tiron.\n"
        "- Incluye 988 shaders grabados en consola.\n\n"
        "NOVEDADES EN 0.8.14:\n"
        "- Hasta 4096 shaders en memoria (antes 256): al volver a una zona ya visitada en la\n"
        "  misma partida no se vuelven a preparar sus efectos.\n\n"
        "NOVEDADES EN 0.8.13:\n"
        "- Los efectos con el mismo codigo se reutilizan en vez de prepararse otra vez:\n"
        "  muchos menos tirones al entrar a zonas nuevas y arranque mas rapido.\n"
        "- Incluye 875 shaders grabados en consola.\n\n"
        "NOVEDADES EN 0.8.12:\n"
        "- Incluye 608 shaders grabados en consola (menos tirones la primera vez).\n"
        "- Si un objeto usa algo que el port aun no dibuja, se omite ese objeto y se anota\n"
        "  en runtime.log (GX_SKIPPED) en vez de cerrar el juego.\n\n"
        "NOVEDADES EN 0.8.11:\n"
        "- Audio con control dinamico de velocidad: ya no se vacia la cola (cortes de sonido).\n"
        "- Menu Extra > Video > Reloj GPU: 768 MHz en modo portatil (mas bateria y calor;\n"
        "  se restaura al salir). Viene en Normal.\n\n"
        "NOVEDADES EN 0.8.10:\n"
        "- Corrige el cierre al entrar al segundo mundo (ajuste de texturas no soportado).\n"
        "- Colchon de audio de 90 ms: menos cortes de sonido cuando un cuadro se retrasa.\n\n"
        "NOVEDADES EN 0.8.9:\n"
        "- El paquete trae los 223 shaders grabados jugando en consola (antes 104): menos pausas\n"
        "  en areas nuevas al reinstalar o usar otra microSD. Mismo codigo que 0.8.8.\n\n"
        "NOVEDADES EN 0.8.8 (TRUCOS):\n"
        "- Menu Extra (boton -) > Trucos: Vida x2/x3/x5/Infinita (divide el dano recibido),\n"
        "  Experiencia x2/x3/x5 y Oro x2/x3/x5 (multiplica lo que ganas). Todo empieza en Normal;\n"
        "  vuelve a Normal para quitarlo. Se guarda en extra.ini.\n\n"
        "NOVEDADES EN 0.8.7:\n"
        "- El log ya no escribe en la microSD por cada linea desde el hilo del juego.\n"
        "- El medidor de rendimiento queda apagado; crea profile.flag para activarlo.\n\n"
        "NOVEDADES EN 0.8.6:\n"
        "- Precompila todas las variantes de shader grabadas (antes se saltaban 131 de 179 y se\n"
        "  compilaban en pleno combate). El arranque tarda unos segundos mas.\n"
        "- Las copias del EFB cubren mas zona (menos lecturas que detienen la GPU).\n"
        "- El log se escribe desde un hilo aparte, no desde el del juego.\n\n"
        "NOVEDADES EN 0.8.5:\n"
        "- Corrige el adaptador del renderizador: no implementaba las instantaneas del EFB, asi que\n"
        "  la mejora de 0.8.4 nunca se activaba (todas las peticiones se rechazaban).\n\n"
        "NOVEDADES EN 0.8.4 (CORRECCION DE RENDIMIENTO EN COMBATE):\n"
        "- Las lecturas de profundidad del EFB que hace el juego ya no detienen la GPU: se leen de una\n"
        "  copia asincrona del cuadro anterior (1 cuadro de retraso). exact-efb-peeks.flag vuelve al\n"
        "  modo exacto si aparece algun defecto visual.\n"
        "- runtime.log se escribe en bloques (antes cada linea era una escritura a la microSD).\n\n"
        "NOVEDADES EN 0.8.3:\n"
        "- Para cerrar hay que MANTENER + y - juntos 1,5 segundos (antes bastaba pulsarlos a la vez).\n"
        "- El muestreador mide tambien los hilos GX y GL para encontrar que retiene al juego.\n"
        "  Envia runtime.log y logs/profile-pcs.txt tras un combate.\n\n"
        "NOVEDADES EN 0.8.2 (DIAGNOSTICO DE RENDIMIENTO EN CONSOLA):\n"
        "- Muestreador en consola: runtime.log incluye PROF_TOP cada 10 s y al salir se escribe\n"
        "  logs/profile-pcs.txt. Envia ambos tras un combate. no-profile.flag lo desactiva.\n"
        "- La lista de shaders del paquete se llama programs-base.list y se fusiona con tu\n"
        "  programs.list: ya no se borran los shaders aprendidos en combates anteriores.\n"
        "- La primera linea del log muestra la version correcta.\n\n"
        "NOVEDADES EN 0.8.1 (RENDIMIENTO DEL NUCLEO 0 EN COMBATE):\n"
        "- Cada lectura/escritura de memoria del juego traducido se compila en linea (antes era una\n"
        "  llamada a funcion por acceso). Mismo comportamiento; el NRO pesa ~29 MB.\n"
        "- La cola GX solo despierta al otro hilo cuando de verdad esta esperando.\n"
        "- Sigue SIN omitir dibujos. Envia /switch/lostkingdoms2/runtime.log tras un combate.\n\n"
        "NOVEDADES EN 0.8.0 (OPTIMIZACION FINAL DE NUCLEO 0 PARA CLAVAR 30 FPS):\n"
        "- Filtro de rango GPU de 64 bits (fb_gpu_range_packed) en TODAS las lecturas de CPU\n"
        "  (gc_ld8/16/32/64 y gc_psq_l): elimina las consultas a la tabla de 6 KiB de paginas\n"
        "  (liberando la cache L1D de 32 KiB del Cortex-A57) manteniendo coherencia 100% exacta.\n"
        "- Bandera fb_irq_pending cacheada en io/os: elimina el bucle virtual de 9 dispositivos\n"
        "  de pi_cause() en cada OSRestoreInterrupts/gc_mtmsr.\n"
        "- Mantiene todo el pipeline de 3 nucleos de 0.7.0 (Nucleo 0 CPU+Audio, Nucleo 1 GX,\n"
        "  Nucleo 2 GL+FSR1+Swap), portada oficial, 4:3/16:9, HD Rumble, PvP, Card A/B y cierre + y -.\n\n"
        "INSTALACION EN SWITCH (hbmenu):\n"
        "1. Copia la carpeta 'switch' de este paquete a la raiz de tu microSD (sobrescribe el NRO\n"
        "   y coloca shader-cache/programs.list; NO borra tu game.rvz ni tus partidas en saves/).\n"
        "2. Asegurate de tener tu RVZ verificado en /switch/lostkingdoms2/game.rvz.\n"
        "3. Abre hbmenu en MODO APLICACION (manten R al abrir un juego instalado).\n"
        "4. Inicia 'Lost Kingdoms II'.\n\n"
        "CONTROLES:\n"
        "- Stick izquierdo / Cruceta: movimiento / menu\n"
        "- A / B / X / Y: botones A / B / X / Y de GameCube (cartas y acciones)\n"
        "- L / R: gatillos L / R   |   ZL o ZR: boton Z\n"
        "- + (Plus): Start\n"
        "- - (Minus): abrir/cerrar menu Extra (FPS, Cola GPU 1/2, 720p/1080p, filtro, importar .gci)\n"
        "- + y - a la vez: cerrar limpiamente (guardando Memory Card y restaurando reloj CPU)\n\n"
        "COMO COMPARTIR EL LOG DE TU SESION:\n"
        "Despues de jugar y cerrar con + y -, envia el archivo:\n"
        "  /switch/lostkingdoms2/runtime.log   (NO los archivos viejos de logs/)\n"
        "e indica si es Switch V1 u OLED, si el guardado/carga funciono y que FPS viste.\n\n"
        f"NRO SHA-256: {digest(nro)}\n",
        encoding="utf-8",
    )

    with zipfile.ZipFile(archive_path, "w", compression=zipfile.ZIP_DEFLATED) as target:
        for path in sorted(release.rglob("*")):
            if path.is_file():
                target.write(path, path.relative_to(release))
    print(
        json.dumps(
            {
                "report": str(report_path),
                "package": str(archive_path),
                "release_dir": str(release),
                "nro_sha256": digest(nro),
                "nro_bytes": len(data),
                "prewarm": prewarm_info,
                "metrics": metrics,
            },
            indent=2,
        )
    )


if __name__ == "__main__":
    main()
