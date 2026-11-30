"""deko3d proof of concept: converts the renderer's GLES 3.1 shaders to the GLSL uam accepts and
compiles every one to a .dksh module, timing each compile.

deko3d differences handled here:
- No default uniform block: loose fragment uniforms go into one std140 block (binding 4; the
  vertex program already uses blocks 0-3). The renderer would upload that block instead of
  calling glUniform*.
- Samplers need explicit bindings: uGxTextureN -> binding N.
- Stages are compiled separately, so varyings get fixed locations by name (both sides use the
  same table) instead of the GL linker's matching.

Usage (WSL): python3 scripts/deko3d_shaders.py sources.glsl out_dir
sources.glsl is a shader-census dump ("//==== vertex" / "//==== fragment" sections).
"""
import hashlib
import json
import re
import subprocess
import sys
import time
from pathlib import Path

UAM = "/opt/devkitpro/tools/bin/uam"
VARYINGS = {"gx_color0": 0, "gx_color1": 1, **{f"gx_tex{i}": 2 + i for i in range(8)},
            **{f"gx_register{i}": 10 + i for i in range(4)}, "gx_fog": 14,
            "gx_eye": 15, "gx_normal": 16, "gx_clip": 17, "gx_gles_clip": 18}
FRAGMENT_BLOCK_BINDING = 4
VERTEX_BLOCK_BINDING = 5  # loose uniforms of a vertex shader (fixed renderer shaders)
FIRST_OTHER_VARYING = 20  # other varying names, sorted, from here (same table for both stages)

# Interface declarations anywhere (minified shaders put several statements on one line); one with
# a layout qualifier right before it is left alone (filtered where used).
VARYING_RE = re.compile(r"(?<![\w)])(\s*)((?:flat\s+|noperspective\s+|smooth\s+)?(?:in|out)\s+(?:(?:highp|mediump|lowp)\s+)?\w+\s+(\w+)\s*;)")
UNIFORM_RE = re.compile(r"(?<![\w)])uniform\s+(?:(highp|mediump|lowp)\s+)?(\w+)\s+(\w+)\s*(?:\[\s*(\d+)\s*\])?\s*;")
STD140 = {"float": (4, 4), "int": (4, 4), "uint": (4, 4), "bool": (4, 4),
          "vec2": (8, 8), "ivec2": (8, 8), "uvec2": (8, 8), "bvec2": (8, 8),
          "vec3": (12, 16), "ivec3": (12, 16), "uvec3": (12, 16), "bvec3": (12, 16),
          "vec4": (16, 16), "ivec4": (16, 16), "uvec4": (16, 16), "bvec4": (16, 16)}


def fnv1a64(text: str) -> int:
    h = 14695981039346656037
    for b in text.encode("utf-8"):
        h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def depth_at(text, index):
    return text.count("{", 0, index) - text.count("}", 0, index)


def is_interface(m, stage, text):
    decl = m.group(2)
    if depth_at(text, m.start()) != 0:
        return False
    return bool(re.search(r"\bout\b", decl)) if stage == "vert" else bool(re.search(r"\bin\b", decl))


def varying_names(source, stage):
    return {m.group(3) for m in VARYING_RE.finditer(source) if is_interface(m, stage, source)}


def convert(source: str, stage: str, varyings: dict):
    """GLSL for uam plus the reflection dkgl needs: block binding, std140 offsets, sampler bindings."""
    s = source.replace("#version 310 es", "#version 460", 1)

    original = s

    def varying(m):
        name, decl = m.group(3), m.group(2)
        if name not in varyings or not is_interface(m, stage, original):
            return m.group(0)
        return f"{m.group(1)}layout(location={varyings[name]}) {decl}"
    s = VARYING_RE.sub(varying, s)

    samplers, members, offset = {}, {}, 0
    kept, block_lines = [], []
    pos = 0
    for m in UNIFORM_RE.finditer(s):
        if depth_at(s, m.start()) != 0 or s[max(0, m.start() - 80):m.start()].rstrip().endswith(")"):
            continue  # inside a block, or already has a layout qualifier
        precision, kind, name, count = m.group(1), m.group(2), m.group(3), m.group(4)
        kept.append(s[pos:m.start()])
        pos = m.end()
        if kind.startswith(("sampler", "isampler", "usampler")):
            binding = samplers.setdefault(name, len(samplers))
            kept.append(f"layout(binding={binding}) uniform {precision + ' ' if precision else ''}{kind} {name};")
            continue
        size, align = STD140[kind]
        n = int(count) if count else 1
        if count:
            size, align = 16 * n, 16  # std140 arrays: 16-byte element stride
        offset = (offset + align - 1) // align * align
        members[name] = {"offset": offset, "type": kind, "count": n, "stride": 16 if count else size}
        offset += size
        block_lines.append(f"    {precision + ' ' if precision else ''}{kind} {name}{'[' + count + ']' if count else ''};\n")
    kept.append(s[pos:])
    s = "".join(kept)
    binding = FRAGMENT_BLOCK_BINDING if stage == "frag" else VERTEX_BLOCK_BINDING
    if block_lines:
        name = "GXFragment" if stage == "frag" else "GXVertexLoose"
        block = f"layout(std140, binding={binding}) uniform {name} {{\n" + "".join(block_lines) + "};\n"
        # After the last precision statement (before any use, outside the #if blocks that held them).
        last = None
        for last in re.finditer(r"(?m)^precision\s+\w+\s+\w+\s*;\s*$", s):
            pass
        at = last.end() + 1 if last else s.find("\n", s.find("#version")) + 1
        s = s[:at] + block + s[at:]
    attributes = {int(m.group(1)): m.group(2) for m in
                  re.finditer(r"layout\s*\(\s*location\s*=\s*(\d+)\s*\)\s*in\s+(?:(?:highp|mediump|lowp)\s+)?(\w+)\s+\w+\s*;", s)} if stage == "vert" else {}
    blocks = {m.group(2): int(m.group(1)) for m in
              re.finditer(r"layout\s*\(\s*std140\s*,\s*binding\s*=\s*(\d+)\s*\)\s*uniform\s+(\w+)\s*\{", s)}
    reflection = {"block_binding": binding if block_lines else None, "block_size": (offset + 15) // 16 * 16,
                  "uniforms": members, "samplers": samplers, "attributes": attributes, "blocks": blocks}
    return s, reflection


def refl_text(r) -> str:
    """The .refl file dkgl reads on the console (one record per line)."""
    lines = []
    if r["block_binding"] is not None:
        lines.append(f"block {r['block_binding']} {r['block_size']}")
    for name, u in r["uniforms"].items():
        lines.append(f"u {name} {u['offset']} {u['type']} {u['count']} {u['stride']}")
    for name, b in r["samplers"].items():
        lines.append(f"s {name} {b}")
    for loc, kind in sorted(r["attributes"].items()):
        lines.append(f"a {loc} {kind}")
    for name, b in r["blocks"].items():
        lines.append(f"B {name} {b}")
    return "\n".join(lines) + "\n"


def main():
    sources, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    # A shader-census dump, or a directory of FB_DUMP_SHADERS files (<stage>-<hash>.glsl).
    if sources.is_dir():
        sections = [("vertex" if f.name.startswith("vert") else "fragment") + "\n" + f.read_text(encoding="utf-8")
                    for f in sorted(sources.glob("*.glsl")) if f.name.startswith(("vert", "frag"))]
    else:
        sections = sources.read_text(encoding="utf-8").split("//==== ")[1:]
    for extra in sys.argv[3:]:  # more census dumps or FB_DUMP_SHADERS directories
        p = Path(extra)
        if p.is_dir():
            sections += [("vertex" if f.name.startswith("vert") else "fragment") + "\n" + f.read_text(encoding="utf-8")
                         for f in sorted(p.glob("*.glsl")) if f.name.startswith(("vert", "frag"))]
        else:
            sections += p.read_text(encoding="utf-8").split("//==== ")[1:]
    # One varying table for every shader, so separately compiled stages agree on locations.
    varyings = dict(VARYINGS)
    others = sorted(set().union(*(varying_names(sec.partition("\n")[2], "vert" if sec.startswith("vertex") else "frag")
                                  for sec in sections)) - set(varyings))
    for i, name in enumerate(others):
        varyings[name] = FIRST_OTHER_VARYING + i
    if FIRST_OTHER_VARYING + len(others) > 31:
        raise SystemExit(f"too many varying names: {others}")
    results, reflections, seen = [], {}, set()
    for section in sections:
        kind, _, text = section.partition("\n")
        stage = "vert" if kind.strip() == "vertex" else "frag"
        digest = f"{fnv1a64(text):016x}"  # dkgl looks shaders up by this hash of the original source
        if (stage, digest) in seen:
            continue
        seen.add((stage, digest))
        glsl = out / f"{stage}-{digest}.glsl"
        converted, reflection = convert(text, stage, varyings)
        reflections[glsl.stem] = reflection
        glsl.write_text(converted, encoding="utf-8")
        glsl.with_suffix(".refl").write_text(refl_text(reflection), encoding="utf-8", newline="\n")
        start = time.perf_counter()
        r = subprocess.run([UAM, "-s", stage, "-o", str(glsl.with_suffix(".dksh")), str(glsl)], capture_output=True, text=True)
        ms = (time.perf_counter() - start) * 1000
        ok = r.returncode == 0 and glsl.with_suffix(".dksh").exists()
        size = glsl.with_suffix(".dksh").stat().st_size if ok else 0
        results.append({"stage": stage, "file": glsl.name, "ok": ok, "ms": round(ms, 1), "dksh_bytes": size,
                        "error": "" if ok else (r.stdout + r.stderr).strip()[:300]})
    (out / "results.json").write_text(json.dumps(results, indent=1), encoding="utf-8")
    # shaders.pak: every .dksh and .refl in one file (one MTP upload instead of hundreds).
    # "DKGLPAK1", u32 count, then per entry u16 name length, name, u32 offset, u32 size; data follows.
    import struct
    entries = sorted(p for p in out.iterdir() if p.suffix in (".dksh", ".refl"))
    header = bytearray(b"DKGLPAK1" + struct.pack("<I", len(entries)))
    index_size = len(header) + sum(2 + len(p.name.encode()) + 8 for p in entries)
    blobs, offset = [], index_size
    for p in entries:
        data = p.read_bytes()
        header += struct.pack("<H", len(p.name.encode())) + p.name.encode() + struct.pack("<II", offset, len(data))
        blobs.append(data)
        offset += len(data)
    (out / "shaders.pak").write_bytes(bytes(header) + b"".join(blobs))
    print(f"shaders.pak: {len(entries)} files, {offset} bytes")
    (out / "reflection.json").write_text(json.dumps({"varyings": varyings, "shaders": reflections}, indent=1), encoding="utf-8")
    for stage in ("vert", "frag"):
        rs = [r for r in results if r["stage"] == stage]
        good = [r for r in rs if r["ok"]]
        if rs:
            print(f"{stage}: {len(good)}/{len(rs)} compiled, avg {sum(r['ms'] for r in good) / max(len(good), 1):.0f} ms, "
                  f"max {max((r['ms'] for r in good), default=0):.0f} ms, avg {sum(r['dksh_bytes'] for r in good) // max(len(good), 1)} bytes")
    for r in [r for r in results if not r["ok"]][:5]:
        print("FAIL", r["file"], r["error"])


if __name__ == "__main__":
    main()
