"""Structural preflight, not proof of runtime compatibility or complete function discovery."""
from collections import Counter
from pathlib import Path
import re
import struct
from common import ROOT, PRIVATE, checked_dol, digest, read_json, write_json


def parse_dol(data):
    if len(data) < 0x100:
        raise ValueError("Truncated DOL header")
    word = lambda offset: struct.unpack_from(">I", data, offset)[0]
    sections = []
    for index in range(18):
        size = word(0x90 + 4 * index)
        if not size:
            continue
        offset, address = word(4 * index), word(0x48 + 4 * index)
        if offset < 0x100 or offset + size > len(data):
            raise ValueError("DOL section outside input file")
        if address < 0x80000000 or address + size > 0x81800000:
            raise ValueError("DOL section outside GameCube MEM1")
        sections.append({"index": index, "kind": "text" if index < 7 else "data",
                         "offset": offset, "address": address, "size": size})
    for left, right in zip(sorted(sections, key=lambda s: s["address"]),
                           sorted(sections, key=lambda s: s["address"])[1:]):
        if left["address"] + left["size"] > right["address"]:
            raise ValueError("Overlapping DOL memory sections")
    entry = word(0xE0)
    if not any(s["kind"] == "text" and s["address"] <= entry < s["address"] + s["size"] for s in sections):
        raise ValueError("Entry point outside executable sections")
    return {"entry": entry, "bss_address": word(0xD8), "bss_size": word(0xDC), "sections": sections}


def parse_symbols(text):
    pattern = r"^(\S+) = (\S+):0x([0-9A-Fa-f]+); // type:function size:0x([0-9A-Fa-f]+)"
    return [{"name": m[1], "section": m[2], "address": int(m[3], 16), "size": int(m[4], 16)}
            for m in re.finditer(pattern, text, re.M)]


def union_size(intervals):
    total = 0
    end = -1
    for start, stop in sorted(intervals):
        total += max(0, stop - max(start, end))
        end = max(end, stop)
    return total


def analyze():
    dol = checked_dol()
    data = dol.read_bytes()
    layout = parse_dol(data)
    symbols = parse_symbols((PRIVATE / "analysis" / "symbols.txt").read_text(encoding="utf-8-sig"))
    executable = [s for s in layout["sections"] if s["kind"] == "text"]
    functions = [s for s in symbols if s["section"] in (".init", ".text") and s["size"]]
    coverage = []
    for section in executable:
        lo, hi = section["address"], section["address"] + section["size"]
        intervals = [(max(lo, f["address"]), min(hi, f["address"] + f["size"])) for f in functions
                     if f["address"] < hi and f["address"] + f["size"] > lo]
        coverage.append({"address": hex(lo), "size": section["size"],
                         "bytes_in_discovered_functions": union_size(intervals)})
    strings = [(m.start(), m.group().decode("ascii")) for m in re.finditer(rb"[ -~]{8,}", data)]
    markers = [{"file_offset": hex(off), "text": value[:500]} for off, value in strings
               if any(token in value for token in ("sysdolphin", "Dolphin OS", "DSPInit", "DVDRead", "Movie/"))]
    assets = sorted(p for p in (PRIVATE / "disc" / "files").rglob("*") if p.is_file())
    extensions = Counter(p.suffix.lower() for p in assets)
    report = {
        "dol_sha256": digest(dol), "layout": layout,
        "discovered_functions": len(functions), "discovery_coverage": coverage,
        "asset_files": len(assets), "asset_bytes": sum(p.stat().st_size for p in assets),
        "asset_extensions": dict(extensions), "rel_files_by_extension": [p.name for p in assets if p.suffix.lower() == ".rel"],
        "sdk_name_candidates": [s for s in functions if re.match(r"^(OS|__OS|GX|__GX|DVD|__DVD|DSP|AX|AI|PAD|SI|EXI|CARD|VI)", s["name"])],
        "string_markers": markers,
        "limits": ["Static discovery only; function boundaries may need correction.",
                   "No REL filename does not rule out code inside archives or runtime-generated code.",
                   "String markers indicate library candidates; they do not establish full engine or DSP compatibility.",
                   "No game entry point has been executed on host or Switch."],
    }
    write_json(PRIVATE / "reports" / "preflight.json", report)
    print(f"Functions: {len(functions)}; assets: {len(assets)}; entry: {layout['entry']:#010x}")
    return report


if __name__ == "__main__":
    analyze()
