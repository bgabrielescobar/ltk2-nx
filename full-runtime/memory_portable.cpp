#include "gcrt/runtime.hpp"
#include "memory_coherence.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>

uint8_t* gc_mem = nullptr;
uint8_t* fb_locked_cache = nullptr;
static uint8_t* aram_bytes = nullptr;

// Software per-4KiB-page write generation tracking.
// Zero syscalls/signals: every guest CPU write already checks fb_gpu_page_flags[page],
// and every DMA/host MEM1 write calls ram_will_write().
static bool ram_tracking = false;
static uint64_t ram_page_gen[FB_COHERENCE_PAGES]{};
static std::atomic<uint64_t> ram_next_gen{1};
static std::atomic<uint64_t> ram_dirty_events{0};

extern "C" void fb_invalid_access(uint32_t ea, size_t size) {
    gcrt::fatal("guest memory outside MEM1/locked-cache: %08x + %zu", ea, size);
}

extern "C" void fb_ram_tracking_mark_written(uint32_t physical, size_t size) {
    physical &= 0x3fffffffu;
    if (!size || physical >= FB_MEM1_BYTES) return;
    if (size > FB_MEM1_BYTES - physical) size = FB_MEM1_BYTES - physical;
    const uint32_t first = physical >> FB_COHERENCE_PAGE_SHIFT;
    const uint32_t last = (physical + static_cast<uint32_t>(size) - 1) >> FB_COHERENCE_PAGE_SHIFT;
    for (uint32_t page = first; page <= last; ++page) {
        if (__atomic_load_n(&fb_gpu_page_flags[page], __ATOMIC_RELAXED) & FB_PAGE_RAM_CLEAN) {
            const uint8_t prev = __atomic_fetch_and(&fb_gpu_page_flags[page], static_cast<uint8_t>(~FB_PAGE_RAM_CLEAN), __ATOMIC_ACQ_REL);
            if (prev & FB_PAGE_RAM_CLEAN) ram_dirty_events.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

namespace gcrt {
bool memory_init() {
    if (gc_mem) return false;  // one guest per process
    gc_mem = static_cast<uint8_t*>(std::aligned_alloc(4096, kRamSize));
    aram_bytes = static_cast<uint8_t*>(std::calloc(kAramSize, 1));
    fb_locked_cache = static_cast<uint8_t*>(std::calloc(65536, 1));
    if (!gc_mem || !aram_bytes || !fb_locked_cache) return false;
    std::memset(gc_mem, 0, kRamSize);
    std::memset(ram_page_gen, 0, sizeof ram_page_gen);
    ram_next_gen.store(1, std::memory_order_relaxed);
    ram_tracking = false;
    ram_dirty_events.store(0, std::memory_order_relaxed);
    return true;
}
uint8_t* aram() { return aram_bytes; }

void ram_tracking_enable() {
    const char* env = std::getenv("FB_RAM_TRACKING");
    if (env && !std::strcmp(env, "0")) {
        ram_tracking = false;
        return;
    }
    ram_tracking = true;
}

uint64_t ram_range_generation(uint32_t physical, uint32_t size) {
    if (!ram_tracking || !size || physical >= kRamSize || size > kRamSize - physical) return 0;
    const uint32_t first = physical >> FB_COHERENCE_PAGE_SHIFT;
    const uint32_t last = (physical + size - 1) >> FB_COHERENCE_PAGE_SHIFT;
    uint64_t newest = 0;
    for (uint32_t page = first; page <= last; ++page) {
        if (!(__atomic_load_n(&fb_gpu_page_flags[page], __ATOMIC_ACQUIRE) & FB_PAGE_RAM_CLEAN)) {
            const uint64_t gen = ram_next_gen.fetch_add(1, std::memory_order_relaxed) + 1;
            __atomic_store_n(&ram_page_gen[page], gen, __ATOMIC_RELEASE);
            __atomic_fetch_or(&fb_gpu_page_flags[page], FB_PAGE_RAM_CLEAN, __ATOMIC_ACQ_REL);
            if (gen > newest) newest = gen;
        } else {
            const uint64_t gen = __atomic_load_n(&ram_page_gen[page], __ATOMIC_ACQUIRE);
            if (gen > newest) newest = gen;
        }
    }
    return newest;
}

uint64_t ram_tracking_faults() { return ram_dirty_events.load(std::memory_order_relaxed); }

void ram_will_write(uint32_t physical, uint32_t size) {
    if (!phys_ok(physical, size)) fatal("DMA outside MEM1: %08x + %u", physical, size);
    fb_ram_tracking_mark_written(physical, size);
}
}
