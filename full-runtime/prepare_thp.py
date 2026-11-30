"""0.8.25: route the game's THPVideoDecode through full-runtime/thp_native.cpp.

GR2E52 main.dol has the Nintendo SDK THP video decoder at 0x80146328 (verified by its marker
parser: FFD8 SOI, FFDB DQT, FFC0 SOF0, FFC4 DHT, FFDA SOS, then the YUV decompressor). The
recompiled body is renamed f_80146328_guest and a wrapper with the original name calls
fb_thp_video_decode, which runs the guest code, a native decoder, or both to compare (FB_THP).
Patches the generated C in place; running it twice changes nothing.
"""
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from common import PRIVATE

ADDRESS = "80146328"


def main():
    game = PRIVATE / "full-runtime/game"
    for path in sorted(game.glob("recomp_*.c")):
        text = path.read_text(encoding="utf-8")
        head = f"void f_{ADDRESS}(gc_ctx* c) {{"
        if f"void f_{ADDRESS}_guest(gc_ctx* c) {{" in text:
            print(f"THP decoder already routed in {path.name}")
            return
        if head not in text:
            continue
        if text.count(head) != 1:
            raise ValueError("THP decoder definition is not unique")
        text = text.replace(head, f"void f_{ADDRESS}_guest(gc_ctx* c) {{", 1)
        text += (f"\n/* prepare_thp.py: THPVideoDecode(file, tileY, tileU, tileV, work) */\n"
                 f"void fb_thp_video_decode(gc_ctx* c);\n"
                 f"void f_{ADDRESS}(gc_ctx* c) {{ fb_thp_video_decode(c); }}\n")
        path.write_text(text, encoding="utf-8")
        print(f"THP decoder routed in {path.name}")
        return
    raise ValueError("THPVideoDecode not found in the recompiled game")


if __name__ == "__main__":
    main()
