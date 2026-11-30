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

VARYING_RE = re.compile(r"^(\s*)((?:flat\s+)?(?:in|out)\s+(?:(?:highp|mediump|lowp)\s+)?\w+\s+(\w+)\s*;)", re.M)
LOOSE_UNIFORM_RE = re.compile(r"^uniform\s+((?:(?:highp|mediump|lowp)\s+)?(?!sampler)\w+\s+\w+(?:\[\d+\])?)\s*;\s*$", re.M)
SAMPLER_RE = re.compile(r"^uniform\s+(?:(?:highp|mediump|lowp)\s+)?sampler2D\s+uGxTexture(\d)\s*;", re.M)


def convert(source: str, stage: str) -> str:
    s = source.replace("#version 310 es", "#version 460", 1)

    def varying(m):
        name = m.group(3)
        if name not in VARYINGS or "layout(" in m.group(2):
            return m.group(0)
        # Only stage interface variables: vertex outputs, fragment inputs.
        decl = m.group(2)
        if (stage == "vert" and " out " not in f" {decl}") or (stage == "frag" and not re.search(r"\bin\b", decl)):
            return m.group(0)
        return f"{m.group(1)}layout(location={VARYINGS[name]}) {decl}"
    s = VARYING_RE.sub(varying, s)
    s = SAMPLER_RE.sub(lambda m: f"layout(binding={m.group(1)}) uniform sampler2D uGxTexture{m.group(1)};", s)
    loose = LOOSE_UNIFORM_RE.findall(s)
    if loose:
        s = LOOSE_UNIFORM_RE.sub("", s)
        block = f"layout(std140, binding={FRAGMENT_BLOCK_BINDING}) uniform GXFragment {{\n" + "".join(f"    {d};\n" for d in loose) + "};\n"
        # After the precision statements, before the first use.
        at = s.find("layout(location=0) out vec4 gxFragmentColor;")
        at = at if at >= 0 else s.find("void main")
        s = s[:at] + block + s[at:]
    return s


def main():
    sources, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    sections = sources.read_text(encoding="utf-8").split("//==== ")[1:]
    results = []
    for section in sections:
        kind, _, text = section.partition("\n")
        stage = "vert" if kind.strip() == "vertex" else "frag"
        digest = hashlib.sha1(text.encode()).hexdigest()[:12]
        glsl = out / f"{stage}-{digest}.glsl"
        glsl.write_text(convert(text, stage), encoding="utf-8")
        start = time.perf_counter()
        r = subprocess.run([UAM, "-s", stage, "-o", str(glsl.with_suffix(".dksh")), str(glsl)], capture_output=True, text=True)
        ms = (time.perf_counter() - start) * 1000
        ok = r.returncode == 0 and glsl.with_suffix(".dksh").exists()
        size = glsl.with_suffix(".dksh").stat().st_size if ok else 0
        results.append({"stage": stage, "file": glsl.name, "ok": ok, "ms": round(ms, 1), "dksh_bytes": size,
                        "error": "" if ok else (r.stdout + r.stderr).strip()[:300]})
    (out / "results.json").write_text(json.dumps(results, indent=1), encoding="utf-8")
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
