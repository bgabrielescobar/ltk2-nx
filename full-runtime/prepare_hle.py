"""0.8.39: route verified hot pure functions in LK2 (GR2E52 rev0) through full-runtime/fb_native_hle.cpp.

Verified instruction-by-instruction against private/full-runtime/game/recomp_*.c from the 0.8.38
on-console profiler dump (logs-20261201-081427/logs/profile-pcs.txt):
  - 0x800F7F04: PSMTXConcat(a=r3, b=r4, ab=r5)        [recomp_021.c]
  - 0x800F8020: PSMTXInverse(src=r3, inv=r4) -> r3    [recomp_021.c]
  - 0x8012054C: MSL sin(double f1) -> f1              [recomp_027.c]
  - 0x8011FFE4: MSL cos(double f1) -> f1              [recomp_027.c]
  - 0x8000551C: memmove(dst=r3, src=r4, n=r5)         [recomp_000.c]

Idempotent: renames each body to f_<addr>_guest and appends a wrapper checking fb_native_hle_enabled
(disabled by sdmc:/switch/lostkingdoms2/no-native-hle.flag). Keeps research/ 100% untouched.
"""
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from common import PRIVATE

HOOKS = [
    ("800F7F04", "fb_hle_PSMTXConcat"),
    ("800F8020", "fb_hle_PSMTXInverse"),
    ("8012054C", "fb_hle_sin"),
    ("8011FFE4", "fb_hle_cos"),
    ("8000551C", "fb_hle_memmove"),
    ("80005434", "fb_hle_memset"),
    ("80005464", "fb_hle_fill_mem"),
    ("800F7EA4", "fb_hle_PSMTXIdentity"),
    ("800F84E4", "fb_hle_PSMTXMultVec"),
    ("800F8538", "fb_hle_PSMTXMultVecSR"),
    ("800F87F4", "fb_hle_PSVECNormalize"),
    ("800F8850", "fb_hle_PSVECMag"),
]


def main():
    game = PRIVATE / "full-runtime/game"
    files = sorted(game.glob("recomp_*.c"))
    for addr, helper in HOOKS:
        head = f"void f_{addr}(gc_ctx* c) {{"
        guest = f"void f_{addr}_guest(gc_ctx* c) {{"
        found = False
        for path in files:
            text = path.read_text(encoding="utf-8")
            if guest in text:
                print(f"HLE {helper} (0x{addr}) already routed in {path.name}")
                found = True
                break
            if head not in text:
                continue
            if text.count(head) != 1:
                raise ValueError(f"HLE target 0x{addr} is not unique in {path.name}")
            text = text.replace(head, guest, 1)
            text += (
                f"\n/* prepare_hle.py: {helper} (0x{addr}) */\n"
                f"extern volatile uint8_t fb_native_hle_enabled;\n"
                f"void {helper}(gc_ctx* c);\n"
                f"void f_{addr}(gc_ctx* c) {{ if (fb_native_hle_enabled) {{ {helper}(c); return; }} f_{addr}_guest(c); }}\n"
            )
            path.write_text(text, encoding="utf-8")
            print(f"HLE {helper} (0x{addr}) routed in {path.name}")
            found = True
            break
        if not found:
            raise ValueError(f"HLE target 0x{addr} ({helper}) not found in recompiled game")


if __name__ == "__main__":
    main()
