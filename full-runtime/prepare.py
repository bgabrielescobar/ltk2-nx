"""Prepare a private, reproducible upstream-runtime integration; never edit research."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from common import ROOT, PRIVATE, checked_dol, digest, write_json

PIN = "5224b8cf0f3fb6611377ab9a3738c6388968d121"


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise RuntimeError("Upstream adaptation no longer matches: " + old[:80])
    return text.replace(old, new, 1)


def main():
    source = ROOT / "research/gc-recomp"
    revision = subprocess.check_output(["git", "-C", str(source), "rev-parse", "HEAD"], text=True).strip()
    if revision != PIN:
        raise RuntimeError("Unreviewed upstream revision")
    checked_dol()
    out = PRIVATE / "full-runtime"
    (out / "include/gcrt").mkdir(parents=True, exist_ok=True)
    (out / "game").mkdir(exist_ok=True)
    (out / "include/arm_neon.h").write_text(
        '''#define SIMDE_ENABLE_NATIVE_ALIASES
#include <simde/arm/neon.h>
#include <math.h>
static inline float64x2_t vcvt_f64_f32(float32x2_t x) {
    simde_float32x2_private a = simde_float32x2_to_private(x);
    simde_float64x2_private b;
    b.values[0] = a.values[0]; b.values[1] = a.values[1];
    return simde_float64x2_from_private(b);
}
static inline float32x2_t vcvt_f32_f64(float64x2_t x) {
    simde_float64x2_private a = simde_float64x2_to_private(x);
    simde_float32x2_private b;
    b.values[0] = (float)a.values[0]; b.values[1] = (float)a.values[1];
    return simde_float32x2_from_private(b);
}
static inline float64x2_t vfmaq_laneq_f64(float64x2_t b, float64x2_t a, float64x2_t c, int lane) {
    simde_float64x2_private av = simde_float64x2_to_private(a),
        bv = simde_float64x2_to_private(b), cv = simde_float64x2_to_private(c);
    bv.values[0] = fma(av.values[0], cv.values[lane], bv.values[0]);
    bv.values[1] = fma(av.values[1], cv.values[lane], bv.values[1]);
    return simde_float64x2_from_private(bv);
}
''', encoding="utf-8")
    header = (source / "runtime/include/gcrt/recomp.h").read_text(encoding="utf-8")
    header = replace_once(header, "#define GC_ROTL(x, n) __builtin_rotateleft32((uint32_t)(x), (uint32_t)(n))",
        "static inline uint32_t fb_rotl(uint32_t x, uint32_t n) { n &= 31; return (x << n) | (x >> ((-n) & 31)); }\n#define GC_ROTL(x, n) fb_rotl((uint32_t)(x), (uint32_t)(n))")
    (out / "include/gcrt/recomp.h").write_text(header, encoding="utf-8")
    os_src = (source / "runtime/src/os.cpp").read_text(encoding="utf-8")
    old = '''    auto* frame = reinterpret_cast<std::uint64_t*>(f->stack + kFiberStack - 160);
    std::memset(frame, 0, 160);
    frame[0] = reinterpret_cast<std::uint64_t>(f);                       // x19
    frame[11] = reinterpret_cast<std::uint64_t>(&gcrt_fiber_start);      // x30'''
    new = '''    auto* frame = reinterpret_cast<std::uint64_t*>(f->stack + kFiberStack - 64);
    std::memset(frame, 0, 64);
    frame[3] = reinterpret_cast<std::uint64_t>(f);  // r12, SysV x86-64
    frame[6] = reinterpret_cast<std::uint64_t>(&gcrt_fiber_start);'''
    (out / "os_host.cpp").write_text(replace_once(os_src, old, new), encoding="utf-8")
    sampler = (source / "runtime/src/sampler.cpp").read_text(encoding="utf-8")
    sampler = replace_once(sampler,
        "#else\n    std::uintptr_t pc = uc->uc_mcontext.pc, fp = uc->uc_mcontext.regs[29], sp = uc->uc_mcontext.sp;\n    std::uintptr_t lr = uc->uc_mcontext.regs[30];",
        "#elif defined(__x86_64__)\n    std::uintptr_t pc = uc->uc_mcontext.gregs[REG_RIP], fp = uc->uc_mcontext.gregs[REG_RBP], sp = uc->uc_mcontext.gregs[REG_RSP];\n    std::uintptr_t lr = 0;\n#else\n    std::uintptr_t pc = uc->uc_mcontext.pc, fp = uc->uc_mcontext.regs[29], sp = uc->uc_mcontext.sp;\n    std::uintptr_t lr = uc->uc_mcontext.regs[30];")
    sampler = replace_once(sampler,
        "#else\n        std::uintptr_t pc = uc->uc_mcontext.pc, fp = uc->uc_mcontext.regs[29];",
        "#elif defined(__x86_64__)\n        std::uintptr_t pc = uc->uc_mcontext.gregs[REG_RIP], fp = uc->uc_mcontext.gregs[REG_RBP];\n#else\n        std::uintptr_t pc = uc->uc_mcontext.pc, fp = uc->uc_mcontext.regs[29];")
    (out / "sampler_host.cpp").write_text(sampler, encoding="utf-8")
    output = subprocess.run([str(ROOT / "tools/bin/gcrecomp.exe"), "--dol", str(checked_dol()),
        "--symbols", str(PRIVATE / "analysis/symbols.txt"), "--config", str(ROOT / "full-runtime/game.cfg"),
        "--out", str(out / "game"), "--files", "32", "--check-returns"],
        capture_output=True, text=True, check=True)
    (out / "translation.txt").write_text(output.stdout + output.stderr, encoding="utf-8")
    write_json(out / "manifest.json", {"upstream": revision, "dol_sha256": digest(checked_dol()),
        "game": "Lost Kingdoms II (GR2E52 rev0)",
        "purpose": "Native host reference, not a Switch executable", "adaptations": [
        "SysV x86-64 fiber and resume assembly", "SIMDe NEON header", "GCC rotate expression",
        "x86-64 sampling context", "SDK context hooks identified in GR2E52 main.dol instructions"],
        "unresolved_debug_vector": "call to 00000060; retained, not stubbed"})
    print(output.stdout + output.stderr)


if __name__ == "__main__":
    main()
