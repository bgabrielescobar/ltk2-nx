"""Map on-console PC sampler output (PROF_TOP lines or logs/profile-pcs.txt) to functions.

Usage (WSL, devkitPro): python3 scripts/symbolize-profile.py profile-pcs.txt [runtime.log] [--elf path] [--top N]
Offsets are image-relative; the NRO image starts at ELF address 0. Keep the ELF of the exact
build that produced the log (its SHA-256 is in VERIFICACION.json of the package).
"""
from pathlib import Path
import argparse
import bisect
import collections
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def load_symbols(elf, nm):
    out = subprocess.run([nm, "-C", "--defined-only", str(elf)], capture_output=True, text=True, check=True).stdout
    syms = []
    for line in out.splitlines():
        parts = line.split(" ", 2)
        if len(parts) == 3 and parts[1] in "tTwW":
            syms.append((int(parts[0], 16), parts[2]))
    syms.sort()
    return [a for a, _ in syms], [n for _, n in syms]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("inputs", nargs="+", type=Path)
    ap.add_argument("--elf", type=Path, default=ROOT / "private/switch-runtime/build/lostkingdoms2-switch.elf")
    ap.add_argument("--nm", default="/opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm")
    ap.add_argument("--top", type=int, default=40)
    ap.add_argument("--thread", choices=("guest", "gx", "gl"), help="only this thread (sampler format 2)")
    args = ap.parse_args()
    addrs, names = load_symbols(args.elf, args.nm)

    def name(off):
        i = bisect.bisect_right(addrs, off) - 1
        return names[i] if i >= 0 else "?"

    pc, lr, stack = collections.Counter(), collections.Counter(), collections.Counter()
    for path in args.inputs:
        for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
            m = re.match(r"(pc|lr|waitstack) (?:(\w+) )?([0-9a-f]+) (\d+)$", line)
            if m:
                if args.thread and m[2] and m[2] != args.thread:
                    continue
                {"pc": pc, "lr": lr, "waitstack": stack}[m[1]][int(m[3], 16)] += int(m[4])
                continue
            m = re.match(r"PROF_TOP off=([0-9a-f]+) n=(\d+)", line)
            if m and not any(p.name.endswith(".txt") for p in args.inputs):
                pc[int(m[1], 16)] += int(m[2])
    for title, table in (("self (PC)", pc), ("callers (LR)", lr), ("on stack while waiting", stack)):
        by_fn = collections.Counter()
        for off, n in table.items():
            by_fn[name(off)] += n
        total = sum(by_fn.values()) or 1
        print(f"== {title}: {total} samples")
        for fn, n in by_fn.most_common(args.top):
            print(f"{100 * n / total:6.2f}% {n:7d} {fn[:140]}")


if __name__ == "__main__":
    main()
