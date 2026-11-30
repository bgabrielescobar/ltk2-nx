"""Embed Dolphin's free replacement coefficients, never a console ROM dump."""
from pathlib import Path
import hashlib
import json
import subprocess
ROOT = Path(__file__).resolve().parents[2]
OUT = Path(__file__).resolve().parent
PIN = "44a1e006d172b426c489581ee1c362b82438438d"
HASH = "d7741279c2e8ec5c5fb318f8fbdd6de6bf583520d288e836a5383233a4238179"
repo = ROOT / "research/dolphin-ax"
data = subprocess.check_output(["git", "-C", str(repo), "show", f"{PIN}:Data/Sys/GC/dsp_coef.bin"])
if len(data) != 4096 or hashlib.sha256(data).hexdigest() != HASH:
    raise RuntimeError("Unreviewed free coefficient image")
header = OUT / "free_coefficients.h"
header.write_text("// Dolphin free replacement coefficient ROM, GPL-2.0-or-later.\n"
    "// Generated from pinned Data/Sys/GC/dsp_coef.bin; see coefficients.lock.json.\n"
    "#pragma once\n#include <stdint.h>\nstatic const uint16_t fb_free_dsp_coefficients[2048] = {\n" +
    "\n".join("    " + ", ".join("0x" + data[i+j:i+j+2].hex() for j in range(0, 32, 2)) + ","
        for i in range(0, len(data), 32)) + "\n};\n", encoding="utf-8")
(OUT / "coefficients.lock.json").write_text(json.dumps({"repository": "https://github.com/dolphin-emu/dolphin",
    "commit": PIN, "path": "Data/Sys/GC/dsp_coef.bin", "bytes": 4096, "sha256": HASH,
    "source_generator": "docs/DSP/free_dsp_rom/generate_coefs.py",
    "description": "Dolphin free DSP ROM replacement; GPL-2.0-or-later; not a Nintendo dump",
    "generated_header_sha256": hashlib.sha256(header.read_bytes()).hexdigest()}, indent=2) + "\n", encoding="utf-8")
print("Verified and embedded free replacement coefficients", HASH)
