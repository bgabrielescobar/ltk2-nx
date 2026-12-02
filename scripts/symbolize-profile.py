"""Map on-console PC sampler output (PROF_TOP lines or logs/profile-pcs.txt) to functions.

Usage (WSL, devkitPro):
  python3 herramientas/symbolize-profile.py --elf path/to/game.elf profile-pcs.txt --by-thread --top 25
  python3 herramientas/symbolize-profile.py --elf path/to/game.elf profile-pcs.txt --thread guest --active

Offsets are image-relative; the NRO image starts at ELF address 0. Always keep the exact ELF
archived alongside each release (private/release/<game>-<ver>-symbols/).
"""
from pathlib import Path
import argparse
import bisect
import collections
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]

IDLE_WAIT_SYMS = {
    "svcWaitProcessWideKeyAtomic",
    "condvarWaitTimeout",
    "__syscall_cond_wait",
    "svcSleepThread",
    "svcArbitrateLock",
    "svcWaitSynchronization",
    "svcWaitSynchronizationSingle",
}


def load_symbols(elf, nm):
    out = subprocess.run([nm, "-C", "--defined-only", str(elf)], capture_output=True, text=True, check=True).stdout
    syms = []
    for line in out.splitlines():
        parts = line.split(" ", 2)
        if len(parts) == 3 and parts[1] in "tTwW":
            syms.append((int(parts[0], 16), parts[2]))
    syms.sort()
    return [a for a, _ in syms], [n for _, n in syms]


def is_idle(fn_name):
    return fn_name in IDLE_WAIT_SYMS


def print_report(label, pc, lr, stack, resolve_name, top, active_only, is_guest_thread=False):
    print(f"\n================ {label} ================")
    for title, table, show_active in (
        ("self (PC)", pc, True),
        ("callers (LR)", lr, True),
        ("on stack while waiting", stack, False),
    ):
        by_fn = collections.Counter()
        for off, n in table.items():
            by_fn[resolve_name(off)] += n
        total = sum(by_fn.values())
        if total == 0:
            continue
        idle_n = sum(n for fn, n in by_fn.items() if is_idle(fn)) if show_active else 0
        active_n = max(1, total - idle_n)
        if show_active:
            print(f"== {title}: {total} total | {total - idle_n} active ({100 * (total - idle_n) / total:.1f}% busy, {100 * idle_n / total:.1f}% waiting)")
        else:
            print(f"== {title}: {total} samples")
        shown = 0
        for fn, n in by_fn.most_common():
            if active_only and show_active and is_idle(fn):
                continue
            tot_pct = 100 * n / total
            if show_active and not is_idle(fn):
                act_pct = 100 * n / active_n
                tag = ""
                if is_guest_thread and act_pct >= 3.0 and re.match(r"^f_8[01][0-9A-Fa-f]{6}$", fn):
                    tag = "  <-- [HLE candidate]"
                print(f"{tot_pct:6.2f}% tot | {act_pct:6.2f}% act | {n:7d}  {fn[:120]}{tag}")
            else:
                print(f"{tot_pct:6.2f}% tot |    --   act | {n:7d}  {fn[:120]}")
            shown += 1
            if shown >= top:
                break


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("inputs", nargs="+", type=Path)
    ap.add_argument("--elf", type=Path, required=True, help="Exact ELF matching the NRO that produced the profile")
    ap.add_argument("--nm", default="/opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm")
    ap.add_argument("--top", type=int, default=30)
    ap.add_argument("--thread", choices=("guest", "gx", "gl"), help="Filter to a single thread (sampler format 2)")
    ap.add_argument("--by-thread", action="store_true", help="Print separate active-CPU breakdowns for guest, gx, gl")
    ap.add_argument("--active", action="store_true", help="Hide idle/condvar wait symbols in self/callers tables")
    args = ap.parse_args()
    addrs, names = load_symbols(args.elf, args.nm)

    def resolve(off):
        i = bisect.bisect_right(addrs, off) - 1
        return names[i] if i >= 0 else "?"

    threads = collections.defaultdict(lambda: (collections.Counter(), collections.Counter(), collections.Counter()))
    all_pc, all_lr, all_stack = collections.Counter(), collections.Counter(), collections.Counter()

    for path in args.inputs:
        for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
            m = re.match(r"(pc|lr|waitstack) (?:(\w+) )?([0-9a-f]+) (\d+)$", line)
            if m:
                kind, thr, off_hex, cnt_s = m[1], m[2] or "all", m[3], m[4]
                if args.thread and thr != args.thread:
                    continue
                off, cnt = int(off_hex, 16), int(cnt_s)
                idx = {"pc": 0, "lr": 1, "waitstack": 2}[kind]
                threads[thr][idx][off] += cnt
                (all_pc, all_lr, all_stack)[idx][off] += cnt
                continue
            m = re.match(r"PROF_TOP (?:thread=(\w+) )?off=([0-9a-f]+) n=(\d+)", line)
            if m and not any(p.name.endswith(".txt") for p in args.inputs):
                thr, off, cnt = m[1] or "all", int(m[2], 16), int(m[3])
                if args.thread and thr != args.thread:
                    continue
                threads[thr][0][off] += cnt
                all_pc[off] += cnt

    if args.by_thread:
        for thr in ("guest", "gx", "gl"):
            if thr in threads:
                pc, lr, st = threads[thr]
                if pc or lr or st:
                    title = {
                        "guest": "GUEST / CORE 0 (Juego recompilado + Audio DSP)",
                        "gx": "GX WORKER (Decodificador GX + deko3d)",
                        "gl": "GL WORKER (Mesa GLES)",
                    }[thr]
                    print_report(title, pc, lr, st, resolve, args.top, args.active, is_guest_thread=(thr == "guest"))
        for thr in sorted(threads):
            if thr not in ("guest", "gx", "gl"):
                pc, lr, st = threads[thr]
                print_report(f"THREAD: {thr}", pc, lr, st, resolve, args.top, args.active, is_guest_thread=False)
    else:
        lbl = f"THREAD: {args.thread}" if args.thread else "ALL THREADS COMBINED"
        print_report(lbl, all_pc, all_lr, all_stack, resolve, args.top, args.active, is_guest_thread=(args.thread == "guest"))


if __name__ == "__main__":
    main()
