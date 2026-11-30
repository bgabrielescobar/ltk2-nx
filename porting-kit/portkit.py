"""Reusable GameCube port intake, bounded diagnostics and reviewed build recipes.

Standard library only. A log is evidence, never executable instructions.
New games receive unreviewed profiles; this tool never copies another game's hooks.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import statistics
import subprocess
import sys

KIT = Path(__file__).resolve().parent
ROOT = KIT.parent


def sha(data):
    return hashlib.sha256(data).hexdigest()


def write_json(path, data):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def inspect_dol(path):
    data = Path(path).read_bytes()
    if len(data) < 0x100:
        raise ValueError("DOL header truncated")
    sections = []
    for n in range(18):
        offset, address, size = (struct.unpack_from(">I", data, base + 4 * n)[0] for base in (0, 0x48, 0x90))
        if not size:
            continue
        if offset < 0x100 or offset + size > len(data):
            raise ValueError("DOL section outside file")
        if not (0x80000000 <= address < 0x81800000) or address + size > 0x81800000:
            raise ValueError("DOL section outside supported 24 MiB cached MEM1")
        sections.append({"index": n, "address": f"0x{address:08X}", "bytes": size, "offset": offset})
    entry = struct.unpack_from(">I", data, 0xE0)[0]
    if not any(s["index"] < 7 and int(s["address"], 16) <= entry < int(s["address"], 16) + s["bytes"] for s in sections):
        raise ValueError("DOL entry is not in a text section")
    return {"sha256": sha(data), "bytes": len(data), "entry": f"0x{entry:08X}", "sections": sections}


def _latest_native_session(text):
    starts=list(re.finditer(r"^Falsebound native prototype(?: \d+\.\d+\.\d+)?\r?$",text,re.M))
    return text[starts[-1].start():] if starts else text


def classify_log(text):
    text=_latest_native_session(text)
    error = next((line for line in text.splitlines() if any(token in line for token in
        ("Rejected runtime/graphics operation:", "CAPTURE_REJECTED:", "fatal:", "AX UNSUPPORTED/INVALID:"))), None)
    result = {"boot_disc_id": None, "diagnosis": "unclassified", "error": error,
              "instructions_in_log_executed": False, "requires_target_retest": True}
    boot = re.search(r"gcrt: booting ([A-Z0-9]{6}),", text)
    if boot:
        result["boot_disc_id"] = boot[1]
    if "invalid VI drawable extent" in text:
        result.update(diagnosis="invalid_native_drawable_extent",
            next_step="Check EGL and native-window dimensions before presentation. Mesa Switch 20.1 can report EGL 0x0 while NWindow owns valid buffers; use verified native dimensions and reject mismatches.")
    elif "invalid LOD range or diagonal anisotropy" in text:
        result.update(diagnosis="rejected_gx_texture_sampler",
            next_step="Record raw GX texture mode words. GX max LOD wins over min in reversed ranges, all 8 max bits are legal, and non-mip filters use only the base image. Validate the renderer path and reserved bits; this graphics error alone does not establish a GCI write failure.")
    elif "RGBA6 blending requires coherent framebuffer fetch" in text:
        result.update(diagnosis="renderer_coherent_fetch_unavailable", placement="disc_found_and_executable_loaded" if boot else "not_established",
            next_step="Query exact GL extension tokens; select a validated compatibility renderer; preserve precision limitation.")
    elif "DSP: microcode" in text and "no model" in text:
        result.update(diagnosis="unsupported_dsp_microcode", next_step="Identify uploaded microcode hash; integrate a real protocol/mixer; do not fake completion.")
    elif "cannot open" in text or "cannot read the disc" in text:
        result.update(diagnosis="disc_io_error", next_step="Check exact device path, filename and original image; retain full I/O error.")
    elif "not the one the port was built from" in text:
        result.update(diagnosis="executable_revision_mismatch", next_step="Verify disc/DOL hashes against the reviewed profile.")
    elif missing := re.search(r"fatal: call to ([0-9a-fA-F]{8}): no recompiled function there \(lr ([0-9a-fA-F]{8})\)", text):
        result.update(diagnosis="untranslated_guest_call", target="0x"+missing[1].upper(),
            link_register="0x"+missing[2].upper(),
            next_step="Match target and LR against the exact DOL and captured RAM; inspect loaded modules and SDK aliases. The log alone does not prove a REL or justify returning success.")
    elif "CARD_WRITER submit failed;" in text:
        result.update(diagnosis="save_writer_thread_start_failed",
            next_step="Inspect the preceding thread error. The in-memory card is retained for final retry; this is not evidence of a durable new save or of corruption. Do not use unsupported thread detach on this SDK.")
    elif save_failure := re.search(r"^(?:SAVE_FILE installed=[01] durable=0 error=\d+.*|SAVE_IMPORT installed=[01] durable=0.*)$",text,re.M):
        result.update(diagnosis="save_write_failure_observed",error=save_failure[0],
            next_step="Inspect installed/durable/error and retained backup paths. Preserve the canonical save and .fb-previous files; do not infer corruption from an unconfirmed commit. Retest recovery and a new-progress save/load on the target.")
    elif clock_failure := re.search(r"^CPU_CLOCK restore .*verified=0$",text,re.M):
        result.update(diagnosis="cpu_clock_restore_unverified",error=clock_failure[0],
            next_step="Inspect expected/observed rate and service errors. Do not claim restoration succeeded; an observed zero can mean the rate query failed. Keep normal-clock.flag for the next diagnostic run.")
    elif error is None and "CAPTURE_END" in text:
        result.update(diagnosis="bounded_host_capture_completed", next_step="Inspect captured frames and metrics; host completion is not console validation.")
    elif error is None and "presents_fps=" in text:
        samples = []
        for line in text.splitlines():
            if line.startswith("PERF seconds="):
                sample = {key: float(value) for key, value in re.findall(r"([A-Za-z_]+)=([0-9]+(?:\.[0-9]+)?)", line)}
                if sample.get("seconds", 0) > 0 and "presents_fps" in sample:
                    samples.append(sample)
        if samples:
            result.update(diagnosis="performance_sampled", samples=len(samples),
                median_presents_fps=statistics.median(s["presents_fps"] for s in samples),
                max_texture_hash_MiB_s=max(s.get("hash_MiB", 0)/s["seconds"] for s in samples),
                measurement_scope="CPU-side call wall times include driver waits and may overlap; do not sum them or infer GPU time.",
                next_step="Compare draw/display/present/swap/link costs in matching scenes; confirm improvement on target.")
    if "CARD_WRITER start mode=joinable" in text:result["save_worker_mode"]="owned-joined"
    exits=re.findall(r"^EXIT_REQUEST status=(\d+) reason=(\S+)",text,re.M)
    finishes=re.findall(r"^EXIT_RESULT status=(\d+) reason=(\S+)",text,re.M)
    if exits:
        result["exit_request"]={"status":int(exits[-1][0]),"reason":exits[-1][1]}
        result["exit_sequence_finished"]=bool(finishes)
        if finishes:result["exit_result"]={"status":int(finishes[-1][0]),"reason":finishes[-1][1]}
        if result["diagnosis"]=="unclassified" and error is None:
            result.update(diagnosis="native_exit_observed",next_step="Inspect the recorded exit reason and input masks. A completed exit sequence does not prove a save or a successful game session.")
    elif re.search(r"^CPU_CLOCK restore ",text,re.M):
        result["exit_reason_recorded"]=False
        result["exit_scope"]="Runtime shutdown reached CPU restoration; cause absent. This alone does not establish normal user exit or save failure."
    return result


def _fields(line):
    return {key: float(value) for key, value in re.findall(r"([A-Za-z_]+)=(-?[0-9]+(?:\.[0-9]+)?)", line)}


def perf_report(text, slow_fps=25.0, *, from_field=None, through_field=None):
    """Groups each PERF line with the CPU_PERF/GPU_WORK lines after it and attributes slow
    intervals with explicit thresholds. Attributions are hints for the next measurement:
    PERF call times are inclusive wall times and may overlap."""
    text=_latest_native_session(text)
    if from_field is not None and through_field is not None and from_field > through_field:
        raise ValueError("--from-field must be at most --through-field")
    intervals = []
    sample = None
    for line in text.splitlines():
        if line.startswith("PERF seconds="):
            sample = _fields(line)
            if sample.get("seconds", 0) > 0 and "presents_fps" in sample:
                intervals.append(sample)
            else:
                sample = None
        elif sample is not None and line.startswith(("CPU_PERF ", "GPU_WORK ", "PRIMITIVE_PERF ")):
            prefix = line.split(" ", 1)[0].lower() + "."
            sample.update({prefix + k: v for k, v in _fields(line).items()})
    if from_field is not None or through_field is not None:
        intervals = [
            sample for sample in intervals if "field" in sample
            and (from_field is None or sample["field"] >= from_field)
            and (through_field is None or sample["field"] <= through_field)
        ]
        if not intervals:
            raise ValueError("No PERF intervals end within the selected field range")
    classes = {}
    worst = []
    for s in intervals:
        wall = s["seconds"] * 1000
        frames = max(s["presents_fps"] * s["seconds"], 1.0)
        gx = s.get("draw_api_ms", 0) + s.get("display_api_ms", 0) + s.get("texture_api_ms", 0)
        busy = s.get("cpu_perf.busy_pct")
        if s["presents_fps"] >= slow_fps: label = "on_target"
        elif s.get("link_ms", 0) >= 0.05 * wall: label = "shader_compile_stall"
        elif s.get("present_ms", 0) / frames >= 20: label = "gpu_wait_in_present"
        elif busy is not None and s.get("cpu_perf.idle_ms", 0) >= 0.3 * wall: label = "guest_idle_waiting"
        elif busy is not None and busy >= 85 and gx + s.get("present_ms", 0) < 0.4 * wall: label = "guest_cpu_bound"
        elif busy is None and gx + s.get("present_ms", 0) + s.get("audio_ms", 0) < 0.4 * wall: label = "unattributed_needs_cpu_perf"
        elif gx >= 0.4 * wall: label = "gx_submission_cpu"
        else: label = "mixed"
        entry = classes.setdefault(label, {"intervals": 0, "fps": []})
        entry["intervals"] += 1
        entry["fps"].append(s["presents_fps"])
        if label != "on_target":
            worst.append({"field": s.get("field"), "fps": s["presents_fps"], "class": label,
                "link_ms": s.get("link_ms"), "present_ms_per_frame": round(s.get("present_ms", 0) / frames, 1),
                "gx_api_ms": round(gx, 1), "busy_pct": busy, "idle_ms": s.get("cpu_perf.idle_ms"),
                "cpu_mhz": s.get("cpu_perf.cpu_mhz"), "submissions": s.get("submissions")})
    summary = {label: {"intervals": v["intervals"], "median_fps": statistics.median(v["fps"])} for label, v in sorted(classes.items())}
    worst.sort(key=lambda w: w["fps"])
    hints = {
        "shader_compile_stall": "Programs linked in-frame. Keep the program list and pre-boot pool; check SHADER_PREWARM and pool_hits on the next run.",
        "gpu_wait_in_present": "The CPU waits for the previous GPU frame (frames_in_flight=1). Compare two-frames.flag and inspect GPU_WORK (late_depth, conversions, uniform_KiB) in the same scene.",
        "guest_idle_waiting": "No guest thread runnable: disc/card I/O, timers or GX sync. Run with GCRT_IDLE_WHY=1 on host for the waiting threads.",
        "guest_cpu_bound": "Translated guest code dominates. Compare CPU_CLOCK boost on/off (normal-clock.flag) and profile hot functions on host.",
        "unattributed_needs_cpu_perf": "GX/present/audio explain under 40% of wall time; the log predates CPU_PERF. Repeat with a build that logs busy/idle.",
        "gx_submission_cpu": "GX command/texture API time dominates. Compare merged primitives and texture validation counters.",
    }
    copies = [s["copies_s"] for s in intervals if "copies_s" in s]
    without_link = [s["presents_fps"] for s in intervals if s.get("link_ms") == 0]
    return {"intervals": len(intervals), "slow_fps_threshold": slow_fps,
        "end_field_filter": {"from": from_field, "through": through_field},
        "measured_seconds": round(sum(s["seconds"] for s in intervals), 3),
        "median_copies_s": statistics.median(copies) if copies else None,
        "no_shader_link": {"intervals": len(without_link),
                           "median_presents_fps": statistics.median(without_link) if without_link else None},
        "median_presents_fps": statistics.median(s["presents_fps"] for s in intervals) if intervals else None,
        "classes": summary, "worst": worst[:12], "next_steps": {k: hints[k] for k in summary if k in hints},
        "measurement_scope": "Heuristic attribution from inclusive wall times; confirm with a controlled A/B in the same scene on the same console model."}


def analyze_perf(args):
    data = Path(args.log).read_bytes()
    result = perf_report(data.decode("utf-8-sig", errors="replace"), args.slow_fps,
                         from_field=args.from_field, through_field=args.through_field)
    result.update(log_sha256=sha(data))
    if args.output:
        write_json(Path(args.output) / "perf.json", result)
    return result


def init_profile(args):
    if not re.fullmatch(r"[A-Z0-9]{6}", args.disc_id):
        raise ValueError("Disc ID must be six uppercase letters/digits")
    target = Path(args.output)
    if target.exists():
        raise ValueError("Refusing to overwrite an existing reviewed profile")
    dol = inspect_dol(args.dol)
    write_json(target, {"schema": 1, "name": args.name, "disc_id": args.disc_id, "dol": dol,
        "status": "intake_only", "reviewed_hooks": [], "supported_dsp_uploads": [],
        "renderer": {"selection": "query_capabilities", "compatibility_precision": "approximate_RGBA6"},
        "required_next_steps": ["Identify SDK context routines by actual instructions", "Generate and inspect unresolved translations",
            "Identify real DSP upload", "Validate boot and frames on host", "Validate on target consoles"],
        "game_bootable": False})
    return {"profile": str(target), "status": "intake_only", "sha256": dol["sha256"]}


def analyze_log(args):
    data = Path(args.log).read_bytes()
    result = classify_log(data.decode("utf-8-sig", errors="replace"))
    result.update(log_sha256=sha(data), bytes=len(data))
    out = Path(args.output)
    out.mkdir(parents=True, exist_ok=True)
    # Content-addressed copy preserves the report even if the source is a temp file.
    (out / (sha(data) + ".log")).write_bytes(data)
    write_json(out / "diagnosis.json", result)
    return result


def recipe(args):
    profile = json.loads(Path(args.profile).read_text(encoding="utf-8-sig"))
    dol = inspect_dol(args.dol)
    expected = profile.get("dol", {}).get("sha256")
    if expected != dol["sha256"]:
        raise ValueError("DOL hash differs from profile")
    reviewed = profile.get("build_adapter") == "falsebound/GYFEA4-rev0" and expected == "f46abfdeb18bc58a5d2de593ac78a5b459e29f205815a7e87c29c8f63a7f6bcb"
    if not reviewed:
        return {"status": "adapter_review_required", "executable_recipe": False,
            "reason": "A different game needs its own hooks, DSP identification and tested build adapter.", "profile_hash_verified": True}
    python_steps = ["full-runtime/prepare.py", "full-runtime/prepare_gx.py", "full-runtime/ax/prepare_coefficients.py", "full-runtime/ax/prepare_sources.py",
                    "full-runtime/portable.py", "switch-runtime/prepare.py", "switch-runtime/fs/prepare.py"]
    commands = [[sys.executable, str(ROOT / path)] for path in python_steps]
    commands += [[sys.executable,str(ROOT/"scripts/scan-embedded-rels.py")],
                 [sys.executable,str(ROOT/"full-runtime/prepare_rel.py"),"--all","--jobs","4"]]
    wsl_root = "/mnt/" + ROOT.drive[0].lower() + ROOT.as_posix()[2:] if ROOT.drive else str(ROOT)
    commands += [["wsl", "-d", "Ubuntu-24.04", "-e", "bash", wsl_root + "/scripts/" + script]
                 for script in ("build-portable-host.sh", "build-full-switch.sh")]
    if args.execute:
        for command in commands:
            subprocess.run(command, cwd=ROOT, check=True)
    return {"status": "executed" if args.execute else "dry_run", "commands": commands,
            "validation_after_build": ["host capture with coherent-fetch extensions disabled", "physical console log and first frame"]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    new = commands.add_parser("init-profile")
    new.add_argument("--name", required=True)
    new.add_argument("--disc-id", required=True)
    new.add_argument("--dol", required=True)
    new.add_argument("--output", required=True)
    new.set_defaults(action=init_profile)
    logs = commands.add_parser("analyze-log")
    logs.add_argument("log")
    logs.add_argument("--output", required=True)
    logs.set_defaults(action=analyze_log)
    perf = commands.add_parser("analyze-perf")
    perf.add_argument("log")
    perf.add_argument("--output")
    perf.add_argument("--slow-fps", type=float, default=25.0)
    perf.add_argument("--from-field", type=int, help="First included PERF end field")
    perf.add_argument("--through-field", type=int, help="Last included PERF end field")
    perf.set_defaults(action=analyze_perf)
    build = commands.add_parser("recipe")
    build.add_argument("profile")
    build.add_argument("--dol", required=True)
    build.add_argument("--execute", action="store_true")
    build.set_defaults(action=recipe)
    args = parser.parse_args()
    try:
        print(json.dumps(args.action(args), indent=2, ensure_ascii=False))
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        print(str(error), file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
