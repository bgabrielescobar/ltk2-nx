#include "memory_coherence.h"
#include "coherence_stats.hpp"
#include "performance.hpp"
#include <cstring>
#include <stdexcept>

uint8_t fb_gpu_page_flags[FB_COHERENCE_PAGES + 1]{};
uint64_t fb_gpu_range_packed = 0;
static void* owner;
static fb_gpu_overlap_fn overlap_fn;
static fb_gpu_access_fn access_fn;
static thread_local bool inside_access;
static fb::CoherenceStats counters;
fb::CoherenceStats fb::coherence_stats() { return counters; }

extern "C" void fb_memory_coherence_install(void* user, fb_gpu_overlap_fn overlap, fb_gpu_access_fn access) {
    owner = user;
    overlap_fn = overlap;
    access_fn = access;
    counters = {};
    __atomic_store_n(&fb_gpu_range_packed, 0ull, __ATOMIC_RELEASE);
    for (uint32_t p = 0; p < FB_COHERENCE_PAGES; ++p)
        __atomic_fetch_and(&fb_gpu_page_flags[p], static_cast<uint8_t>(~FB_PAGE_GPU_RESIDENT), __ATOMIC_ACQ_REL);
}

extern "C" void fb_memory_gpu_range(uint32_t physical, size_t size) {
    physical &= 0x3fffffffu;
    if (!size || !overlap_fn || !access_fn) return;
    if (physical >= FB_MEM1_BYTES || size > FB_MEM1_BYTES - physical)
        throw std::out_of_range("GPU copy outside MEM1");
    const uint32_t first = physical >> FB_COHERENCE_PAGE_SHIFT;
    const uint32_t last = (physical + static_cast<uint32_t>(size) - 1) >> FB_COHERENCE_PAGE_SHIFT;
    for (uint32_t page = first; page <= last; ++page)
        __atomic_fetch_or(&fb_gpu_page_flags[page], FB_PAGE_GPU_RESIDENT, __ATOMIC_RELEASE);
    // Include an 8-byte pre-guard so any unaligned size<=8 load crossing into first<<12 hits the slow check.
    const uint32_t lo_byte = (first << FB_COHERENCE_PAGE_SHIFT) >= 8u ? (first << FB_COHERENCE_PAGE_SHIFT) - 8u : 0u;
    const uint32_t hi_byte = (last + 1u) << FB_COHERENCE_PAGE_SHIFT;
    uint64_t cur = __atomic_load_n(&fb_gpu_range_packed, __ATOMIC_RELAXED);
    for (;;) {
        const uint32_t cur_lo = static_cast<uint32_t>(cur);
        const uint32_t cur_span = static_cast<uint32_t>(cur >> 32);
        uint32_t next_lo = lo_byte;
        uint32_t next_hi = hi_byte;
        if (cur_span != 0u) {
            const uint32_t cur_hi = cur_lo + cur_span;
            if (cur_lo < next_lo) next_lo = cur_lo;
            if (cur_hi > next_hi) next_hi = cur_hi;
        }
        const uint64_t next = (static_cast<uint64_t>(next_hi - next_lo) << 32) | next_lo;
        if (next == cur) break;
        if (__atomic_compare_exchange_n(&fb_gpu_range_packed, &cur, next, true, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) break;
    }
}

extern "C" void fb_memory_cpu_access(uint32_t physical, size_t size, int write) {
    if (inside_access || !overlap_fn || !access_fn) return;
    if (!size || physical >= FB_MEM1_BYTES || size > FB_MEM1_BYTES - physical)
        throw std::out_of_range("CPU coherence range outside MEM1");
    struct Guard {
        Guard() { inside_access = true; }
        ~Guard() { inside_access = false; }
    } guard;
    if (overlap_fn(owner, physical, size)) {
        if (write) ++counters.cpu_writes;
        else ++counters.cpu_reads;
        fb::AccumulateTime elapsed(counters.access_us);
        access_fn(owner, physical, size, write);
    }
    const uint32_t first = physical >> FB_COHERENCE_PAGE_SHIFT;
    const uint32_t last = (physical + static_cast<uint32_t>(size) - 1) >> FB_COHERENCE_PAGE_SHIFT;
    for (uint32_t page = first; page <= last; ++page) {
        if (overlap_fn(owner, page << FB_COHERENCE_PAGE_SHIFT, 1u << FB_COHERENCE_PAGE_SHIFT) != 0)
            __atomic_fetch_or(&fb_gpu_page_flags[page], FB_PAGE_GPU_RESIDENT, __ATOMIC_RELEASE);
        else
            __atomic_fetch_and(&fb_gpu_page_flags[page], static_cast<uint8_t>(~FB_PAGE_GPU_RESIDENT), __ATOMIC_ACQ_REL);
    }
}

extern "C" __attribute__((weak)) void fb_ram_tracking_mark_written(uint32_t, size_t) {}

extern "C" void fb_memory_cpu_read_slow(uint32_t physical, size_t size) {
    if (!size || physical >= FB_MEM1_BYTES || size > FB_MEM1_BYTES - physical)
        throw std::out_of_range("CPU read range outside MEM1");
    const uint32_t first = physical >> FB_COHERENCE_PAGE_SHIFT;
    const uint32_t last = (physical + static_cast<uint32_t>(size) - 1) >> FB_COHERENCE_PAGE_SHIFT;
    for (uint32_t page = first; page <= last; ++page) {
        if (__atomic_load_n(&fb_gpu_page_flags[page], __ATOMIC_ACQUIRE) & FB_PAGE_GPU_RESIDENT) {
            fb_memory_cpu_access(physical, size, 0);
            return;
        }
    }
}

extern "C" void fb_memory_cpu_write_slow(uint32_t physical, size_t size) {
    if (!size || physical >= FB_MEM1_BYTES || size > FB_MEM1_BYTES - physical)
        throw std::out_of_range("CPU write range outside MEM1");
    const uint32_t first = physical >> FB_COHERENCE_PAGE_SHIFT;
    const uint32_t last = (physical + static_cast<uint32_t>(size) - 1) >> FB_COHERENCE_PAGE_SHIFT;
    uint8_t any_gpu = 0;
    uint8_t any_clean = 0;
    for (uint32_t page = first; page <= last; ++page) {
        const uint8_t f = __atomic_load_n(&fb_gpu_page_flags[page], __ATOMIC_ACQUIRE);
        any_gpu |= f & FB_PAGE_GPU_RESIDENT;
        any_clean |= f & FB_PAGE_RAM_CLEAN;
    }
    if (any_clean) fb_ram_tracking_mark_written(physical, size);
    if (any_gpu) fb_memory_cpu_access(physical, size, 1);
}
