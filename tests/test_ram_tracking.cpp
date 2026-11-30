#include "memory_coherence.h"
#include "gcrt/runtime.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>

namespace gcrt {
[[noreturn]] void fatal(const char* fmt, ...) {
    std::fprintf(stderr, "FATAL: %s\n", fmt);
    std::abort();
}
}

static int gpu_overlap_calls = 0;
static int gpu_access_calls = 0;
static uint32_t active_gpu_page = 0xFFFFFFFFu;

static int fake_overlap(void*, uint32_t phys, size_t size) {
    ++gpu_overlap_calls;
    const uint32_t first = phys >> 12;
    const uint32_t last = (phys + static_cast<uint32_t>(size) - 1) >> 12;
    return active_gpu_page >= first && active_gpu_page <= last;
}

static void fake_access(void*, uint32_t, size_t, int write) {
    ++gpu_access_calls;
    if (write) active_gpu_page = 0xFFFFFFFFu;
}

int main() {
    assert(gcrt::memory_init());
    gcrt::ram_tracking_enable();

    // 1. Querying a clean range yields a stable non-zero generation.
    const uint64_t g1 = gcrt::ram_range_generation(0x100000, 0x2000);
    assert(g1 > 0);
    assert(gcrt::ram_range_generation(0x100000, 0x2000) == g1);

    // 2. Guest CPU read must NOT dirty the tracked range.
    fb_memory_cpu_touch(0x80100100u, 4, 0);
    assert(gcrt::ram_range_generation(0x100000, 0x2000) == g1);

    // 3. Guest CPU write to page 0x101 MUST dirty the range and advance generation.
    fb_memory_cpu_touch(0x80101004u, 4, 1);
    const uint64_t g2 = gcrt::ram_range_generation(0x100000, 0x2000);
    assert(g2 > g1);
    assert(gcrt::ram_range_generation(0x100000, 0x2000) == g2);

    // 4. Multi-page write (e.g. HLE memcpy) spanning an interior tracked page must dirty it.
    const uint64_t g3 = gcrt::ram_range_generation(0x202000, 0x1000);
    assert(g3 > 0);
    fb_memory_cpu_touch(0x80200000u, 0x4000, 1);
    const uint64_t g4 = gcrt::ram_range_generation(0x202000, 0x1000);
    assert(g4 > g3);

    // 5. DMA write (ram_will_write) must dirty tracked pages.
    const uint64_t g5 = gcrt::ram_range_generation(0x300000, 0x1000);
    gcrt::ram_will_write(0x300020, 64);
    const uint64_t g6 = gcrt::ram_range_generation(0x300000, 0x1000);
    assert(g6 > g5);

    // 6. Coexistence with GPU resident copy bit 0 on the exact same page.
    fb_memory_coherence_install(nullptr, fake_overlap, fake_access);
    active_gpu_page = 0x400; // 0x400000
    fb_memory_gpu_range(0x400000, 0x1000);
    const uint64_t g7 = gcrt::ram_range_generation(0x400000, 0x1000);
    assert((fb_gpu_page_flags[0x400] & (FB_PAGE_GPU_RESIDENT | FB_PAGE_RAM_CLEAN)) == (FB_PAGE_GPU_RESIDENT | FB_PAGE_RAM_CLEAN));
    // Read triggers GPU coherence, does NOT clear RAM_CLEAN bit.
    const int before_access = gpu_access_calls;
    fb_memory_cpu_touch(0x80400010u, 4, 0);
    assert(gpu_access_calls == before_access + 1);
    assert(gcrt::ram_range_generation(0x400000, 0x1000) == g7);
    // Write triggers BOTH RAM dirty and GPU coherence.
    fb_memory_cpu_touch(0x80400010u, 4, 1);
    assert(gpu_access_calls == before_access + 2);
    assert(gcrt::ram_range_generation(0x400000, 0x1000) > g7);

    std::puts("PASS software RAM write tracking and GPU coherence coexistence");
    return 0;
}
