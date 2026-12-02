"""Bounded guest-address adaptation shared by the host reference and Switch."""
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from common import ROOT, PRIVATE


def once(text, old, new):
    if text.count(old) != 1:
        raise RuntimeError("Portable adaptation mismatch: " + old[:70])
    return text.replace(old, new, 1)


def write_changed(path, text):
    data = text.encode("utf-8")
    if not path.exists() or path.read_bytes() != data:
        path.write_bytes(data)


def prepare(out, switch=False):
    source = ROOT / "research/gc-recomp/runtime"
    (out / "include/gcrt").mkdir(parents=True, exist_ok=True)
    write_changed(out / "include/memory_coherence.h", (ROOT / "full-runtime/memory_coherence.h").read_text(encoding="utf-8"))
    header = (PRIVATE / "full-runtime/include/gcrt/recomp.h").read_text(encoding="utf-8")
    # Fast gather-pipe store (direct bswap+memcpy instead of byte-by-byte loop) and
    # 2-branch MEM1-first gc_ld*/gc_st* (IO/EFB/Locked-Cache/invalid fall into cold path).
    header = once(header,
        '''static inline int gc_gather_store(uint32_t ea, uint64_t v, unsigned size) {
    uint32_t f = gc_gp.fill;
    if (ea != 0xCC008000u) return 0;
    for (unsigned k = 0; k < size; ++k) gc_gp.bytes[f + k] = (uint8_t)(v >> (8 * (size - 1 - k)));
    f += size;
    gc_gp.fill = f;
    if (f >= GC_GATHER_BATCH) gc_gather_burst();
    return 1;
}

static inline uint32_t gc_ld32(uint8_t* m, uint32_t ea) {
    if (GC_UNLIKELY(gc_is_io(ea))) return gc_io_read32(ea);
    uint32_t v;
    memcpy(&v, m + ea, 4);
    return __builtin_bswap32(v);
}
static inline uint32_t gc_ld16(uint8_t* m, uint32_t ea) {
    if (GC_UNLIKELY(gc_is_io(ea))) return gc_io_read16(ea);
    uint16_t v;
    memcpy(&v, m + ea, 2);
    return __builtin_bswap16(v);
}
static inline uint32_t gc_ld8(uint8_t* m, uint32_t ea) {
    if (GC_UNLIKELY(gc_is_io(ea))) return gc_io_read8(ea);
    return m[ea];
}
static inline uint64_t gc_ld64(uint8_t* m, uint32_t ea) {
    if (GC_UNLIKELY(gc_is_io(ea))) return ((uint64_t)gc_io_read32(ea) << 32) | gc_io_read32(ea + 4);
    uint64_t v;
    memcpy(&v, m + ea, 8);
    return __builtin_bswap64(v);
}
static inline void gc_st32(uint8_t* m, uint32_t ea, uint32_t v) {
    if (GC_UNLIKELY(gc_is_io(ea))) { if (!gc_gather_store(ea, v, 4)) gc_io_write32(ea, v); return; }
    GC_WATCH_STORE(ea, 4, v);
    v = __builtin_bswap32(v);
    memcpy(m + ea, &v, 4);
}
static inline void gc_st16(uint8_t* m, uint32_t ea, uint32_t v) {
    if (GC_UNLIKELY(gc_is_io(ea))) { if (!gc_gather_store(ea, v & 0xFFFF, 2)) gc_io_write16(ea, (uint16_t)v); return; }
    GC_WATCH_STORE(ea, 2, v);
    uint16_t h = __builtin_bswap16((uint16_t)v);
    memcpy(m + ea, &h, 2);
}
static inline void gc_st8(uint8_t* m, uint32_t ea, uint32_t v) {
    if (GC_UNLIKELY(gc_is_io(ea))) { if (!gc_gather_store(ea, v & 0xFF, 1)) gc_io_write8(ea, (uint8_t)v); return; }
    GC_WATCH_STORE(ea, 1, v);
    m[ea] = (uint8_t)v;
}
static inline void gc_st64(uint8_t* m, uint32_t ea, uint64_t v) {
    if (GC_UNLIKELY(gc_is_io(ea))) { if (!gc_gather_store(ea, v, 8)) gc_io_write64(ea, v); return; }
    GC_WATCH_STORE(ea, 8, v);
    v = __builtin_bswap64(v);
    memcpy(m + ea, &v, 8);
}''',
        '''static inline int gc_gather_store(uint32_t ea, uint64_t v, unsigned size) {
    if (ea != 0xCC008000u) return 0;
    uint32_t f = gc_gp.fill;
    if (size == 4) { uint32_t be = __builtin_bswap32((uint32_t)v); memcpy(gc_gp.bytes + f, &be, 4); }
    else if (size == 8) { uint64_t be = __builtin_bswap64(v); memcpy(gc_gp.bytes + f, &be, 8); }
    else if (size == 2) { uint16_t be = __builtin_bswap16((uint16_t)v); memcpy(gc_gp.bytes + f, &be, 2); }
    else { gc_gp.bytes[f] = (uint8_t)v; }
    f += size;
    gc_gp.fill = f;
    if (GC_UNLIKELY(f >= GC_GATHER_BATCH)) gc_gather_burst();
    return 1;
}

/* Guest loads/stores: the MEM1 fast path is forced inline into translated code (the
   0.8.0 NRO had ~35 outlined copies of each, so every guest access was a call that made
   the caller spill its register locals); IO, EFB, locked cache and invalid addresses go
   to one cold out-of-line function per access kind. Semantics are unchanged. */
#define GC_ACCESS_INLINE static inline __attribute__((always_inline))
#define GC_ACCESS_COLD static __attribute__((noinline, cold))
GC_ACCESS_COLD uint32_t gc_ld32_slow(uint8_t* m, uint32_t ea) {
    if (gc_is_io(ea)) return gc_io_read32(ea);
    uint32_t v; memcpy(&v, fb_guest_read(m, ea, 4), 4);
    return __builtin_bswap32(v);
}
GC_ACCESS_INLINE uint32_t gc_ld32(uint8_t* m, uint32_t ea) {
    uint32_t physical = ea & 0x3fffffffu;
    if (__builtin_expect((ea >> 30) != 1u && physical <= 0x1800000u - 4u, 1)) {
        fb_memory_cpu_touch_phys(physical, 4, 0);
        uint32_t v; memcpy(&v, m + physical, 4);
        return __builtin_bswap32(v);
    }
    return gc_ld32_slow(m, ea);
}
GC_ACCESS_COLD uint32_t gc_ld16_slow(uint8_t* m, uint32_t ea) {
    if (gc_is_io(ea)) return gc_io_read16(ea);
    uint16_t v; memcpy(&v, fb_guest_read(m, ea, 2), 2);
    return __builtin_bswap16(v);
}
GC_ACCESS_INLINE uint32_t gc_ld16(uint8_t* m, uint32_t ea) {
    uint32_t physical = ea & 0x3fffffffu;
    if (__builtin_expect((ea >> 30) != 1u && physical <= 0x1800000u - 2u, 1)) {
        fb_memory_cpu_touch_phys(physical, 2, 0);
        uint16_t v; memcpy(&v, m + physical, 2);
        return __builtin_bswap16(v);
    }
    return gc_ld16_slow(m, ea);
}
GC_ACCESS_COLD uint32_t gc_ld8_slow(uint8_t* m, uint32_t ea) {
    if (gc_is_io(ea)) return gc_io_read8(ea);
    uint8_t v; memcpy(&v, fb_guest_read(m, ea, 1), 1);
    return v;
}
GC_ACCESS_INLINE uint32_t gc_ld8(uint8_t* m, uint32_t ea) {
    uint32_t physical = ea & 0x3fffffffu;
    if (__builtin_expect((ea >> 30) != 1u && physical < 0x1800000u, 1)) {
        fb_memory_cpu_touch_phys(physical, 1, 0);
        uint8_t v; memcpy(&v, m + physical, 1);
        return v;
    }
    return gc_ld8_slow(m, ea);
}
GC_ACCESS_COLD uint64_t gc_ld64_slow(uint8_t* m, uint32_t ea) {
    if (gc_is_io(ea)) return ((uint64_t)gc_io_read32(ea) << 32) | gc_io_read32(ea + 4);
    uint64_t v; memcpy(&v, fb_guest_read(m, ea, 8), 8);
    return __builtin_bswap64(v);
}
GC_ACCESS_INLINE uint64_t gc_ld64(uint8_t* m, uint32_t ea) {
    uint32_t physical = ea & 0x3fffffffu;
    if (__builtin_expect((ea >> 30) != 1u && physical <= 0x1800000u - 8u, 1)) {
        fb_memory_cpu_touch_phys(physical, 8, 0);
        uint64_t v; memcpy(&v, m + physical, 8);
        return __builtin_bswap64(v);
    }
    return gc_ld64_slow(m, ea);
}
GC_ACCESS_COLD void gc_st32_slow(uint8_t* m, uint32_t ea, uint32_t v) {
    if (gc_is_io(ea)) { if (!gc_gather_store(ea, v, 4)) gc_io_write32(ea, v); return; }
    GC_WATCH_STORE(ea, 4, v);
    uint32_t h = __builtin_bswap32(v);
    memcpy(fb_guest_write(m, ea, 4), &h, 4);
}
GC_ACCESS_INLINE void gc_st32(uint8_t* m, uint32_t ea, uint32_t v) {
    uint32_t physical = ea & 0x3fffffffu;
    if (__builtin_expect((ea >> 30) != 1u && physical <= 0x1800000u - 4u, 1)) {
        GC_WATCH_STORE(ea, 4, v);
        fb_memory_cpu_touch_phys(physical, 4, 1);
        uint32_t h = __builtin_bswap32(v);
        memcpy(m + physical, &h, 4);
        return;
    }
    if (__builtin_expect(ea == 0xCC008000u, 1)) {
        uint32_t f = gc_gp.fill;
        uint32_t be = __builtin_bswap32(v);
        memcpy(gc_gp.bytes + f, &be, 4);
        f += 4u;
        gc_gp.fill = f;
        if (GC_UNLIKELY(f >= GC_GATHER_BATCH)) gc_gather_burst();
        return;
    }
    gc_st32_slow(m, ea, v);
}
GC_ACCESS_COLD void gc_st16_slow(uint8_t* m, uint32_t ea, uint32_t v) {
    if (gc_is_io(ea)) { if (!gc_gather_store(ea, v & 0xFFFF, 2)) gc_io_write16(ea, (uint16_t)v); return; }
    GC_WATCH_STORE(ea, 2, v);
    uint16_t h = __builtin_bswap16((uint16_t)v);
    memcpy(fb_guest_write(m, ea, 2), &h, 2);
}
GC_ACCESS_INLINE void gc_st16(uint8_t* m, uint32_t ea, uint32_t v) {
    uint32_t physical = ea & 0x3fffffffu;
    if (__builtin_expect((ea >> 30) != 1u && physical <= 0x1800000u - 2u, 1)) {
        GC_WATCH_STORE(ea, 2, v);
        fb_memory_cpu_touch_phys(physical, 2, 1);
        uint16_t h = __builtin_bswap16((uint16_t)v);
        memcpy(m + physical, &h, 2);
        return;
    }
    if (__builtin_expect(ea == 0xCC008000u, 1)) {
        uint32_t f = gc_gp.fill;
        uint16_t be = __builtin_bswap16((uint16_t)v);
        memcpy(gc_gp.bytes + f, &be, 2);
        f += 2u;
        gc_gp.fill = f;
        if (GC_UNLIKELY(f >= GC_GATHER_BATCH)) gc_gather_burst();
        return;
    }
    gc_st16_slow(m, ea, v);
}
GC_ACCESS_COLD void gc_st8_slow(uint8_t* m, uint32_t ea, uint32_t v) {
    if (gc_is_io(ea)) { if (!gc_gather_store(ea, v & 0xFF, 1)) gc_io_write8(ea, (uint8_t)v); return; }
    GC_WATCH_STORE(ea, 1, v);
    uint8_t h = (uint8_t)v;
    memcpy(fb_guest_write(m, ea, 1), &h, 1);
}
GC_ACCESS_INLINE void gc_st8(uint8_t* m, uint32_t ea, uint32_t v) {
    uint32_t physical = ea & 0x3fffffffu;
    if (__builtin_expect((ea >> 30) != 1u && physical < 0x1800000u, 1)) {
        GC_WATCH_STORE(ea, 1, v);
        fb_memory_cpu_touch_phys(physical, 1, 1);
        uint8_t h = (uint8_t)v;
        memcpy(m + physical, &h, 1);
        return;
    }
    if (__builtin_expect(ea == 0xCC008000u, 1)) {
        uint32_t f = gc_gp.fill;
        gc_gp.bytes[f] = (uint8_t)v;
        f += 1u;
        gc_gp.fill = f;
        if (GC_UNLIKELY(f >= GC_GATHER_BATCH)) gc_gather_burst();
        return;
    }
    gc_st8_slow(m, ea, v);
}
GC_ACCESS_COLD void gc_st64_slow(uint8_t* m, uint32_t ea, uint64_t v) {
    if (gc_is_io(ea)) { if (!gc_gather_store(ea, v, 8)) gc_io_write64(ea, v); return; }
    GC_WATCH_STORE(ea, 8, v);
    uint64_t h = __builtin_bswap64(v);
    memcpy(fb_guest_write(m, ea, 8), &h, 8);
}
GC_ACCESS_INLINE void gc_st64(uint8_t* m, uint32_t ea, uint64_t v) {
    uint32_t physical = ea & 0x3fffffffu;
    if (__builtin_expect((ea >> 30) != 1u && physical <= 0x1800000u - 8u, 1)) {
        GC_WATCH_STORE(ea, 8, v);
        fb_memory_cpu_touch_phys(physical, 8, 1);
        uint64_t h = __builtin_bswap64(v);
        memcpy(m + physical, &h, 8);
        return;
    }
    if (__builtin_expect(ea == 0xCC008000u, 1)) {
        uint32_t f = gc_gp.fill;
        uint64_t be = __builtin_bswap64(v);
        memcpy(gc_gp.bytes + f, &be, 8);
        f += 8u;
        gc_gp.fill = f;
        if (GC_UNLIKELY(f >= GC_GATHER_BATCH)) gc_gather_burst();
        return;
    }
    gc_st64_slow(m, ea, v);
}''')
    header = once(header, "memset(m + ea, 0, 32);", "memset(fb_guest_write(m, ea, 32), 0, 32);")
    header = once(header,
        '''static inline void gc_psq_l(gc_ctx* c, uint8_t* m, uint32_t ea, uint32_t w, uint32_t i, double* ps0, double* ps1) {
    uint32_t gqr = c->gqr[i];
    uint32_t type = gqr_load_type(gqr);
    if (type == 0) {
        *ps0 = (double)gc_u2f(gc_ld32(m, ea));
        *ps1 = w ? 1.0 : (double)gc_u2f(gc_ld32(m, ea + 4));
        return;
    }
    uint32_t size = (type == 4 || type == 6) ? 1 : 2;
    uint32_t a = size == 1 ? gc_ld8(m, ea) : gc_ld16(m, ea);
    *ps0 = gc_dequantize(gqr, type, a);
    if (w) {
        *ps1 = 1.0;
    } else {
        uint32_t b = size == 1 ? gc_ld8(m, ea + 1) : gc_ld16(m, ea + 2);
        *ps1 = gc_dequantize(gqr, type, b);
    }
}

static inline void gc_psq_st(gc_ctx* c, uint8_t* m, uint32_t ea, uint32_t w, uint32_t i, double ps0, double ps1) {
    uint32_t gqr = c->gqr[i];
    uint32_t type = gqr_store_type(gqr);
    if (type == 0) {
        gc_st32(m, ea, gc_f2u((float)ps0));
        if (!w) gc_st32(m, ea + 4, gc_f2u((float)ps1));
        return;
    }
    uint32_t size = (type == 4 || type == 6) ? 1 : 2;
    uint32_t a = gc_quantize(gqr, type, ps0);
    if (size == 1) gc_st8(m, ea, a); else gc_st16(m, ea, a);
    if (!w) {
        uint32_t b = gc_quantize(gqr, type, ps1);
        if (size == 1) gc_st8(m, ea + 1, b); else gc_st16(m, ea + 2, b);
    }
}''',
        '''GC_ACCESS_COLD void gc_psq_l_quant(uint32_t gqr, uint32_t type, uint8_t* m, uint32_t ea, uint32_t w, double* ps0, double* ps1) {
    uint32_t size = (type == 4 || type == 6) ? 1 : 2;
    uint32_t a = size == 1 ? gc_ld8(m, ea) : gc_ld16(m, ea);
    *ps0 = gc_dequantize(gqr, type, a);
    if (w) {
        *ps1 = 1.0;
    } else {
        uint32_t b = size == 1 ? gc_ld8(m, ea + 1) : gc_ld16(m, ea + 2);
        *ps1 = gc_dequantize(gqr, type, b);
    }
}
GC_ACCESS_INLINE void gc_psq_l(gc_ctx* c, uint8_t* m, uint32_t ea, uint32_t w, uint32_t i, double* ps0, double* ps1) {
    uint32_t gqr = c->gqr[i];
    uint32_t type = gqr_load_type(gqr);
    if (__builtin_expect(type == 0, 1)) {
        if (!w) {
            uint32_t physical = ea & 0x3fffffffu;
            if (__builtin_expect((ea >> 30) != 1u && physical <= 0x1800000u - 8u, 1)) {
                fb_memory_cpu_touch_phys(physical, 8, 0);
                uint64_t v; memcpy(&v, m + physical, 8);
                v = __builtin_bswap64(v);
                *ps0 = (double)gc_u2f((uint32_t)(v >> 32));
                *ps1 = (double)gc_u2f((uint32_t)v);
                return;
            }
        }
        *ps0 = (double)gc_u2f(gc_ld32(m, ea));
        *ps1 = w ? 1.0 : (double)gc_u2f(gc_ld32(m, ea + 4));
        return;
    }
    gc_psq_l_quant(gqr, type, m, ea, w, ps0, ps1);
}

GC_ACCESS_COLD void gc_psq_st_quant(uint32_t gqr, uint32_t type, uint8_t* m, uint32_t ea, uint32_t w, double ps0, double ps1) {
    uint32_t size = (type == 4 || type == 6) ? 1 : 2;
    uint32_t a = gc_quantize(gqr, type, ps0);
    if (size == 1) gc_st8(m, ea, a); else gc_st16(m, ea, a);
    if (!w) {
        uint32_t b = gc_quantize(gqr, type, ps1);
        if (size == 1) gc_st8(m, ea + 1, b); else gc_st16(m, ea + 2, b);
    }
}
GC_ACCESS_INLINE void gc_psq_st(gc_ctx* c, uint8_t* m, uint32_t ea, uint32_t w, uint32_t i, double ps0, double ps1) {
    uint32_t gqr = c->gqr[i];
    uint32_t type = gqr_store_type(gqr);
    if (__builtin_expect(type == 0, 1)) {
        if (!w) {
            uint32_t physical = ea & 0x3fffffffu;
            if (__builtin_expect((ea >> 30) != 1u && physical <= 0x1800000u - 8u, 1)) {
                uint64_t v = ((uint64_t)gc_f2u((float)ps0) << 32) | gc_f2u((float)ps1);
                GC_WATCH_STORE(ea, 8, v);
                fb_memory_cpu_touch_phys(physical, 8, 1);
                v = __builtin_bswap64(v);
                memcpy(m + physical, &v, 8);
                return;
            }
            if (ea == 0xCC008000u) {
                uint64_t v = ((uint64_t)gc_f2u((float)ps0) << 32) | gc_f2u((float)ps1);
                gc_gather_store(ea, v, 8);
                return;
            }
        }
        gc_st32(m, ea, gc_f2u((float)ps0));
        if (!w) gc_st32(m, ea + 4, gc_f2u((float)ps1));
        return;
    }
    gc_psq_st_quant(gqr, type, m, ea, w, ps0, ps1);
}''')
    declarations = '''#include "memory_coherence.h"
extern uint8_t* fb_locked_cache;
void fb_invalid_access(uint32_t ea, size_t size) __attribute__((noreturn));
static inline uint8_t* fb_guest_pointer(uint8_t* m, uint32_t ea, size_t size) {
    uint32_t physical = ea & 0x3fffffffu;
    if (__builtin_expect((ea >> 30) != 1u && size && size <= 0x1800000u && physical <= 0x1800000u - (uint32_t)size, 1))
        return m + physical;
    if (ea >= 0xe0000000u && ea < 0xe0010000u && size <= 0xe0010000u - ea)
        return fb_locked_cache + (ea - 0xe0000000u);
    fb_invalid_access(ea, size);
}
static inline uint8_t* fb_guest_read(uint8_t* m, uint32_t ea, size_t size) {
    uint32_t physical = ea & 0x3fffffffu;
    if (__builtin_expect((ea >> 30) != 1u && size && size <= 0x1800000u && physical <= 0x1800000u - (uint32_t)size, 1)) {
        fb_memory_cpu_touch_phys(physical, size, 0);
        return m + physical;
    }
    if (ea >= 0xe0000000u && ea < 0xe0010000u && size <= 0xe0010000u - ea)
        return fb_locked_cache + (ea - 0xe0000000u);
    fb_invalid_access(ea, size);
}
static inline uint8_t* fb_guest_write(uint8_t* m, uint32_t ea, size_t size) {
    uint32_t physical = ea & 0x3fffffffu;
    if (__builtin_expect((ea >> 30) != 1u && size && size <= 0x1800000u && physical <= 0x1800000u - (uint32_t)size, 1)) {
        fb_memory_cpu_touch_phys(physical, size, 1);
        return m + physical;
    }
    if (ea >= 0xe0000000u && ea < 0xe0010000u && size <= 0xe0010000u - ea)
        return fb_locked_cache + (ea - 0xe0000000u);
    fb_invalid_access(ea, size);
}
'''
    header = once(header, "extern uint8_t* gc_mem;", "extern uint8_t* gc_mem;\n" + declarations)
    write_changed(out / "include/gcrt/recomp.h", header)
    runtime = (source / "include/gcrt/runtime.hpp").read_text(encoding="utf-8")
    runtime = once(runtime, "return gc_mem + virtual_address;", "return fb_guest_pointer(gc_mem, virtual_address, 1);")
    runtime = once(runtime, "return gc_mem + 0x80000000u + (physical & 0x01FFFFFFu);", "return fb_guest_pointer(gc_mem, physical & 0x3FFFFFFFu, 1);")
    write_changed(out / "include/gcrt/runtime.hpp", runtime)
    cpu = (source / "src/cpu.cpp").read_text(encoding="utf-8")
    cpu = once(cpu, '#include "gcrt/runtime.hpp"', '#include "gcrt/runtime.hpp"\n#include "gcrt/gx.hpp"\n#include "frontend_clock.hpp"\n#include "rel_runtime.h"\nextern "C" void fb_dump_unknown_call(const gc_ctx*,std::uint32_t);')
    cpu = once(cpu, 'if ((address & 3) || index >= table.size()) return nullptr;\n    return table[index];',
        'if ((address & 3) || index >= table.size()) return fb_rel_lookup(address);\n    return table[index] ? table[index] : fb_rel_lookup(address);')
    cpu = once(cpu, 'return std::uint64_t(t.tv_sec) * 1000000000ull + std::uint64_t(t.tv_nsec);',
        'return fb_guest_clock_ns(std::uint64_t(t.tv_sec) * 1000000000ull + std::uint64_t(t.tv_nsec));')
    cpu = once(cpu, 'if (!f) fatal("call to %08x: no recompiled function there (lr %08x)", target, c->lr);',
        'if (!f) { fb_dump_unknown_call(c,target); fatal("call to %08x: no recompiled function there (lr %08x)", target, c->lr); }')
    cpu = once(cpu, "gc_mem + 0xE0000000u + (cache & 0x3FFF)", "fb_guest_pointer(gc_mem, 0xE0000000u + (cache & 0x3FFF), 1)")
    cpu = once(cpu, "    if (l & 0x10) std::memcpy(lc, phys(mem), bytes);",
        "    gx_before_dma(mem,bytes,!(l&0x10));\n    if (!(l & 0x10)) ram_will_write(mem, bytes);\n    if (l & 0x10) std::memcpy(lc, phys(mem), bytes);")
    write_changed(out / "cpu_portable.cpp", cpu)
    native = (source / "src/natives.cpp").read_text(encoding="utf-8")
    native = once(native, "return gc_mem + ea;", "auto* pointer=fb_guest_read(gc_mem,ea,size); fb_memory_cpu_touch(ea,size,1); return pointer;")
    native = once(native, "gc_mem + p;", "fb_guest_read(gc_mem, p, 1);")
    native = once(native, "gc_mem + first;", "fb_guest_read(gc_mem, first, 1);")
    write_changed(out / "natives_portable.cpp", native)
    dsp = (source / "src/dsp.cpp").read_text(encoding="utf-8")
    dsp = once(dsp, "return phys_ok(address, size) ? phys(address) : nullptr;",
        "if (!phys_ok(address,size)) return nullptr;\n        fb_memory_cpu_touch(address,size,0); fb_memory_cpu_touch(address,size,1);\n        return phys(address);")
    dsp = once(dsp, "gx_before_dma(mm, length, to_main);",
        "gx_before_dma(mm, length, to_main);\n        if (to_main) ram_will_write(mm, length);")
    write_changed(out / "dsp_portable.cpp", dsp)
    # Mark CP FIFO bursts (including GXBeginDisplayList) and DI inquiry writes for RAM tracking.
    # Also make the GX worker thread owned/joined (zero detach on Switch), synchronize attach(),
    # propagate worker exceptions cleanly to the guest thread, raise queue to 2 MiB, and use a
    # 2 KiB feed threshold when threaded so Core 1 overlaps display-list-heavy frames immediately.
    gx_src = (source / "src/gx.cpp").read_text(encoding="utf-8").replace("\r\n", "\n")
    gx_src = once(gx_src, "#include <deque>", "#include <deque>\n#include <exception>\nextern \"C\" __attribute__((weak)) void fb_sampler_register_thread(unsigned);")
    gx_src = once(gx_src, "constexpr std::size_t kFeedThreshold = 32 * 1024;",
        "constexpr std::size_t kFeedThreshold = 32 * 1024;\nconstexpr std::size_t kThreadedFeedThreshold = 2 * 1024;")
    gx_src = once(gx_src,
        '''struct Worker {
    // Bytes the guest may run ahead of the worker, about a frame of commands.
    static constexpr std::size_t kQueueLimit = 512 * 1024;
    struct Item {
        std::vector<std::uint8_t> bytes;
        std::function<void()> task;
        std::uint32_t fifo_end = 0;
        unsigned epoch = 0;
    };
    std::mutex mutex;
    std::condition_variable work, progress;
    std::deque<Item> items;
    std::size_t queued = 0;
    bool busy = false;
    std::thread thread;
    std::thread::id id;

    void start() {
        thread = std::thread([this] {
            id = std::this_thread::get_id();
            backend->attach();
            for (;;) {
                Item item;
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    work.wait(lock, [this] { return !items.empty(); });
                    item = std::move(items.front());
                    items.pop_front();
                    busy = true;
                }
                if (item.task) item.task();
                else backend->feed(item.bytes.data(), item.bytes.size());
                if (item.fifo_end && item.epoch == gp_epoch.load(std::memory_order_relaxed))
                    gp_read.store(item.fifo_end, std::memory_order_release);
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    queued -= item.bytes.size();
                    busy = false;
                }
                progress.notify_all();
            }
        });
        thread.detach();
    }
    void post(Item item) {
        std::unique_lock<std::mutex> lock(mutex);
        progress.wait(lock, [this] { return queued < kQueueLimit; });
        queued += item.bytes.size();
        items.push_back(std::move(item));
        work.notify_one();
    }
    void drain() {
        std::unique_lock<std::mutex> lock(mutex);
        progress.wait(lock, [this] { return items.empty() && !busy; });
    }
    bool on_worker() const { return std::this_thread::get_id() == id; }
};''',
        '''struct Worker {
    // Bytes the guest may run ahead of the worker: 2 MiB keeps split-screen PvP from stalling Core 0.
    static constexpr std::size_t kQueueLimit = 2 * 1024 * 1024;
    struct Item {
        std::vector<std::uint8_t> bytes;
        std::function<void()> task;
        std::uint32_t fifo_end = 0;
        unsigned epoch = 0;
    };
    std::mutex mutex;
    std::condition_variable work, progress;
    std::deque<Item> items;
    std::size_t queued = 0;
    bool busy = false;
    bool attached = false;
    bool stopping = false;
    // Wake-ups are system calls on Switch: signal only a side that is actually waiting.
    bool worker_waiting = false;
    unsigned guest_waiting = 0;
    std::exception_ptr failure;
    std::thread thread;
    std::thread::id id;

    void start() {
        thread = std::thread([this] {
            {
                std::lock_guard<std::mutex> lock(mutex);
                id = std::this_thread::get_id();
            }
            if (fb_sampler_register_thread) fb_sampler_register_thread(1); // Switch diagnostics only
            try {
                backend->attach();
            } catch (...) {
                std::lock_guard<std::mutex> lock(mutex);
                failure = std::current_exception();
                attached = true;
                progress.notify_all();
                return;
            }
            {
                std::lock_guard<std::mutex> lock(mutex);
                attached = true;
            }
            progress.notify_all();
            for (;;) {
                Item item;
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    worker_waiting = true;
                    work.wait(lock, [this] { return stopping || !items.empty(); });
                    worker_waiting = false;
                    if (stopping && items.empty()) return;
                    item = std::move(items.front());
                    items.pop_front();
                    busy = true;
                }
                try {
                    if (item.task) item.task();
                    else backend->feed(item.bytes.data(), item.bytes.size());
                    if (item.fifo_end && item.epoch == gp_epoch.load(std::memory_order_relaxed))
                        gp_read.store(item.fifo_end, std::memory_order_release);
                } catch (...) {
                    std::lock_guard<std::mutex> lock(mutex);
                    failure = std::current_exception();
                    queued -= item.bytes.size();
                    items.clear();
                    queued = 0;
                    busy = false;
                    progress.notify_all();
                    return;
                }
                bool wake;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    queued -= item.bytes.size();
                    busy = false;
                    wake = guest_waiting != 0;
                }
                if (wake) progress.notify_all();
            }
        });
        std::unique_lock<std::mutex> lock(mutex);
        progress.wait(lock, [this] { return attached; });
        if (failure) std::rethrow_exception(failure);
    }
    void stop() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
        }
        work.notify_all();
        if (thread.joinable()) thread.join();
    }
    void post(Item item) {
        std::unique_lock<std::mutex> lock(mutex);
        if (!(queued < kQueueLimit || failure || stopping)) {
            ++guest_waiting;
            progress.wait(lock, [this] { return queued < kQueueLimit || failure || stopping; });
            --guest_waiting;
        }
        if (failure) std::rethrow_exception(failure);
        if (stopping) return;
        queued += item.bytes.size();
        items.push_back(std::move(item));
        if (worker_waiting) work.notify_one();
    }
    void drain() {
        std::unique_lock<std::mutex> lock(mutex);
        if (!((items.empty() && !busy) || failure)) {
            ++guest_waiting;
            progress.wait(lock, [this] { return (items.empty() && !busy) || failure; });
            --guest_waiting;
        }
        if (failure) std::rethrow_exception(failure);
    }
    bool on_worker() const { return std::this_thread::get_id() == id; }
};''')
    gx_src = once(gx_src, "        pending.reserve(kFeedThreshold + GC_GATHER_BATCH);",
        "        pending.reserve(kThreadedFeedThreshold + GC_GATHER_BATCH);")
    gx_src = once(gx_src, "if (phys_ok(wptr, 32)) std::memcpy(phys(wptr), b, 32);",
        "if (phys_ok(wptr, 32)) { ram_will_write(wptr, 32); std::memcpy(phys(wptr), b, 32); }")
    gx_src = once(gx_src,
        "static const std::size_t threshold = std::getenv(\"GCRT_GX_EAGER\") ? 32 : kFeedThreshold;",
        "static const bool eager = std::getenv(\"GCRT_GX_EAGER\") != nullptr;\n            const std::size_t threshold = eager ? 32 : (worker ? kThreadedFeedThreshold : kFeedThreshold);")
    gx_src = once(gx_src,
        "const GxSyncStats& gx_sync_stats() { return sync_stats; }\n\n} // namespace gcrt",
        "const GxSyncStats& gx_sync_stats() { return sync_stats; }\n\nvoid gx_stop_worker() {\n    if (worker) {\n        gx_flush();\n        worker->stop();\n        delete worker;\n        worker = nullptr;\n    }\n}\n\n} // namespace gcrt\n\nextern \"C\" void fb_gx_stop(void) { gcrt::gx_stop_worker(); }\n")
    # Deferred EFB peeks (FB_DEFERRED_EFB=1, set by the Switch frontend): see deferred_efb.inc.
    deferred = (ROOT / "full-runtime/deferred_efb.inc").read_text(encoding="utf-8")
    gx_src = once(gx_src, "struct Efb final : EfbAccess {", deferred + "\nstruct Efb final : EfbAccess {")
    gx_src = once(gx_src, "        gx_call([&] { value = backend->peek(depth, x, y); });\n        return value;",
        "        if (deferred_efb_peek(depth, x, y, value)) return value;\n        gx_call([&] { value = backend->peek(depth, x, y); });\n        return value;")
    gx_src = gx_src.rstrip("\n") + '''
extern "C" void fb_gx_efb_frame_end(void) { gcrt::gx_efb_frame_end(); }
extern "C" void fb_gx_efb_stats(unsigned long long* out) {
    out[0] = gcrt::deferred_efb.hits.load(); out[1] = gcrt::deferred_efb.misses.load();
    out[2] = gcrt::deferred_efb.requests.load(); out[3] = gcrt::deferred_efb.refused.load();
    out[4] = gcrt::deferred_efb.in_handler.load(); out[5] = gcrt::deferred_efb.total.load();
}
'''
    write_changed(out / "gx_portable.cpp", gx_src)
    gx_starlet_src = (source / "src/gx_starlet.cpp").read_text(encoding="utf-8").replace("\r\n", "\n")
    gx_starlet_src = once(gx_starlet_src, "#include <memory>", "#include <memory>\n#include <mutex>\n\nextern \"C\" __attribute__((weak)) void fb_gx_attach_renderer(void) {}")
    gx_starlet_src = once(gx_starlet_src, "std::map<std::uint32_t, Xfb> xfbs;", "std::mutex xfbs_mutex;\nstd::map<std::uint32_t, Xfb> xfbs;")
    gx_starlet_src = once(gx_starlet_src, "xfbs[destination] = {plan.width, plan.height, plan.stride};",
        "{ std::lock_guard<std::mutex> lock(xfbs_mutex); xfbs[destination] = {plan.width, plan.height, plan.stride}; }")
    gx_starlet_src = once(gx_starlet_src,
        "    void feed(const std::uint8_t* bytes, std::size_t size) override {",
        "    void attach() override { fb_gx_attach_renderer(); }\n    void feed(const std::uint8_t* bytes, std::size_t size) override {")
    gx_starlet_src = once(gx_starlet_src,
        "bool xfb_info(std::uint32_t address, int& width, int& height, std::size_t& stride) {\n    auto it = xfbs.find(address);",
        "bool xfb_info(std::uint32_t address, int& width, int& height, std::size_t& stride) {\n    std::lock_guard<std::mutex> lock(xfbs_mutex);\n    auto it = xfbs.find(address);")
    write_changed(out / "gx_starlet_portable.cpp", gx_starlet_src)
    di_src = (source / "src/di.cpp").read_text(encoding="utf-8")
    di_src = once(di_src, "if (phys_ok(mar, 32)) std::memcpy(phys(mar), info, std::min<std::uint32_t>(length, 32));",
        "if (phys_ok(mar, 32)) { const auto n = std::min<std::uint32_t>(length, 32); ram_will_write(mar, n); std::memcpy(phys(mar), info, n); }")
    # 0.8.16: file overlay (translations) under <patch root>/files; see disc_overlay.inc.
    di_src = once(di_src, "namespace gcrt {\nnamespace {", "#include <string>\n" +
        (ROOT / "full-runtime/disc_overlay.inc").read_text(encoding="utf-8") + "namespace gcrt {\nnamespace {")
    di_src = once(di_src,
        "    try {\n        disc->read(offset, destination, size);\n        return true;\n    } catch (const starlet::disc::DiscError& e) {",
        "    try {\n        auto real = [](std::uint64_t at, void* to, std::size_t n) { disc->read(at, to, n); return true; };\n"
        "        return overlay::read(offset, static_cast<std::uint8_t*>(destination), size, real);\n"
        "    } catch (const starlet::disc::DiscError& e) {")
    di_src = once(di_src, "    register_device(0x6000, 0x40, &di);\n    return true;",
        "    register_device(0x6000, 0x40, &di);\n"
        "    try { overlay::init([](std::uint64_t at, void* to, std::size_t n) { disc->read(at, to, n); return true; }); }\n"
        "    catch (const starlet::disc::DiscError& e) { log(\"DISC_PATCH disabled: %s\\n\", e.what()); }\n"
        "    return true;")
    write_changed(out / "di_portable.cpp", di_src)
    si_src = (source / "src/si.cpp").read_text(encoding="utf-8")
    si_src = once(si_src, '#include "gcrt/devices.hpp"', '#include "gcrt/devices.hpp"\n#include "presentation_options.h"')
    si_src = once(si_src,
        "        if (o < 0x30) {\n            if (o % 12 == 0) outbuf[o / 12] = v;\n            return;\n        }",
        "        if (o < 0x30) {\n            if (o % 12 == 0) {\n                const unsigned chan = o / 12;\n                outbuf[chan] = v;\n                if (((v >> 16) & 0xFFu) == 0x40u && fb_si_rumble_callback)\n                    fb_si_rumble_callback(chan, ((v & 1u) && !(v & 2u)) ? 1 : 0);\n            }\n            return;\n        }")
    write_changed(out / "si_portable.cpp", si_src)
    io_src = (source / "src/io.cpp").read_text(encoding="utf-8").replace("\r\n", "\n")
    io_src = once(io_src, "void interrupts_changed() {\n    if ((pi_cause() & pi_device.mask) || decrementer_pending()) {\n        raise_attention();\n    }\n}",
        "extern \"C\" volatile std::uint8_t fb_irq_pending = 0;\nvoid interrupts_changed() {\n    const bool pending = (pi_cause() & pi_device.mask) || decrementer_pending();\n    fb_irq_pending = pending ? 1 : 0;\n    if (pending) {\n        raise_attention();\n    }\n}")
    if switch:
        import re
        io_src = re.sub(r"\bpipe\b", "fb_gather_pipe", io_src)
        write_changed(out / "io_switch.cpp", io_src)
    else:
        write_changed(out / "io_portable.cpp", io_src)
    os_src = (source / "src/os.cpp" if switch else PRIVATE / "full-runtime/os_host.cpp").read_text(encoding="utf-8").replace("\r\n", "\n")
    os_src = once(os_src, "#include <sys/mman.h>", "// Portable stacks: allocated from the application heap.\nextern \"C\" volatile std::uint8_t fb_irq_pending;")
    os_src = once(os_src, "munmap(f->stack, kFiberStack);", "std::free(f->stack);")
    os_src = once(os_src, "void* stack = mmap(nullptr, kFiberStack, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);", "void* stack = std::aligned_alloc(16, kFiberStack);")
    os_src = once(os_src, "if (stack == MAP_FAILED)", "if (!stack)")
    os_src = once(os_src, "mprotect(f->stack, 4096, PROT_NONE);", "// No page-protection API is required by this adapter.")
    os_src = once(os_src,
        '''        any = true;
    }
    return any;''',
        '''        any = true;
    }
    fb_irq_pending = (decrementer_pending() || (pi_cause() & pi_mask())) ? 1 : 0;
    return any;''')
    os_src = once(os_src,
        '''    if (!(old & MSR_EE) && (value & MSR_EE)) {
        run_due_events();
        deliver_pending(c);
    }''',
        '''    if (!(old & MSR_EE) && (value & MSR_EE)) {
        if (__builtin_expect(gc_attn || fb_irq_pending || virtual_time, 0)) {
            run_due_events();
            deliver_pending(c);
        }
    }''')
    write_changed(out / "os_portable.cpp", os_src)
    if not switch:
        sampler = (PRIVATE / "full-runtime/sampler_host.cpp").read_text(encoding="utf-8")
        sampler = once(sampler, "gc_mem + 0x800000E4u", "fb_guest_pointer(gc_mem, 0x800000E4u, 4)")
        write_changed(out / "sampler_host.cpp", sampler)
    print("Prepared bounded CPU accesses, software RAM tracking, DMA hooks and stacks:", out)


if __name__ == "__main__":
    prepare(PRIVATE / "portable-runtime")
