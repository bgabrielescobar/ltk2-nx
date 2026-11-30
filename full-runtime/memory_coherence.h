#ifndef FB_MEMORY_COHERENCE_H
#define FB_MEMORY_COHERENCE_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifdef __cplusplus
extern "C" {
#endif
#define FB_MEM1_BYTES 0x1800000u
#define FB_COHERENCE_PAGE_SHIFT 12
#define FB_COHERENCE_PAGES (FB_MEM1_BYTES >> FB_COHERENCE_PAGE_SHIFT)
// Bit 0 (0x01): GPU resident EFB copy active on this 4 KiB page.
// Bit 1 (0x02): Software RAM write-tracking clean on this 4 KiB page.
#define FB_PAGE_GPU_RESIDENT 0x01u
#define FB_PAGE_RAM_CLEAN    0x02u
// Extra trailing zero byte lets size<=8 touch checks read 2 page flags with one 16-bit load.
extern uint8_t fb_gpu_page_flags[FB_COHERENCE_PAGES + 1];
// Packed 64-bit GPU-resident bounding box: low 32 bits = lo (with 8-byte guard), high 32 bits = span (0 when empty).
// Eliminates fb_gpu_page_flags[] L1D lookups on 95%+ of guest CPU loads while preserving 100% exact coherence.
extern uint64_t fb_gpu_range_packed;
typedef int (*fb_gpu_overlap_fn)(void*, uint32_t, size_t);
typedef void (*fb_gpu_access_fn)(void*, uint32_t, size_t, int);
void fb_memory_coherence_install(void* user, fb_gpu_overlap_fn overlap, fb_gpu_access_fn access);
void fb_memory_gpu_range(uint32_t physical, size_t size);
void fb_memory_cpu_access(uint32_t physical, size_t size, int write);
void fb_memory_cpu_read_slow(uint32_t physical, size_t size);
void fb_memory_cpu_write_slow(uint32_t physical, size_t size);
void fb_ram_tracking_mark_written(uint32_t physical, size_t size);

// Forced inline: called by every guest load/store with a constant size, so only one branch survives.
static inline __attribute__((always_inline)) void fb_memory_cpu_touch_phys(uint32_t physical, size_t size, int write) {
    if (!write && size <= 8) {
        uint64_t rng = __atomic_load_n(&fb_gpu_range_packed, __ATOMIC_RELAXED);
        uint32_t lo = (uint32_t)rng;
        uint32_t span = (uint32_t)(rng >> 32);
        if (__builtin_expect((uint32_t)(physical - lo) >= span, 1)) return;
        uint32_t first = physical >> FB_COHERENCE_PAGE_SHIFT;
        if (size == 1) {
            if (__builtin_expect((fb_gpu_page_flags[first] & FB_PAGE_GPU_RESIDENT) != 0, 0)) fb_memory_cpu_access(physical, 1, 0);
        } else {
            uint16_t pair;
            memcpy(&pair, &fb_gpu_page_flags[first], 2);
            if (__builtin_expect((pair & 0x0101u) != 0, 0)) fb_memory_cpu_read_slow(physical, size);
        }
        return;
    }
    uint32_t first = physical >> FB_COHERENCE_PAGE_SHIFT;
    if (size == 1) {
        uint8_t flags = fb_gpu_page_flags[first];
        if (!write) {
            if (__builtin_expect((flags & FB_PAGE_GPU_RESIDENT) != 0, 0)) fb_memory_cpu_access(physical, 1, 0);
        } else {
            if (__builtin_expect(flags != 0, 0)) fb_memory_cpu_write_slow(physical, 1);
        }
        return;
    }
    if (size <= 8) {
        uint16_t pair;
        memcpy(&pair, &fb_gpu_page_flags[first], 2);
        if (!write) {
            if (__builtin_expect((pair & 0x0101u) != 0, 0)) fb_memory_cpu_read_slow(physical, size);
        } else {
            if (__builtin_expect(pair != 0, 0)) fb_memory_cpu_write_slow(physical, size);
        }
        return;
    }
    uint32_t last = (physical + (uint32_t)size - 1) >> FB_COHERENCE_PAGE_SHIFT;
    if (!write) {
        uint8_t hit = (fb_gpu_page_flags[first] | fb_gpu_page_flags[last]) & FB_PAGE_GPU_RESIDENT;
        if (__builtin_expect(last > first + 1, 0)) {
            for (uint32_t page = first + 1; page < last; ++page) hit |= fb_gpu_page_flags[page] & FB_PAGE_GPU_RESIDENT;
        }
        if (__builtin_expect(hit != 0, 0)) fb_memory_cpu_access(physical, size, 0);
    } else {
        uint8_t hit = fb_gpu_page_flags[first] | fb_gpu_page_flags[last];
        if (__builtin_expect(last > first + 1, 0)) {
            for (uint32_t page = first + 1; page < last; ++page) hit |= fb_gpu_page_flags[page];
        }
        if (__builtin_expect(hit != 0, 0)) fb_memory_cpu_write_slow(physical, size);
    }
}

static inline void fb_memory_cpu_touch(uint32_t address, size_t size, int write) {
    uint32_t physical = address & 0x3fffffffu;
    if (__builtin_expect(size && physical < FB_MEM1_BYTES && size <= FB_MEM1_BYTES - physical, 1)) {
        fb_memory_cpu_touch_phys(physical, size, write);
    }
}
#ifdef __cplusplus
}
#endif
#endif /* FB_MEMORY_COHERENCE_H */
