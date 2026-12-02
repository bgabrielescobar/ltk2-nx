// System load for the FPS overlay and SYS_LOAD log lines (0.8.24). Game-independent.
//  CPU: per application core (0-2), 1 - idle ticks / elapsed ticks over ~1 s. The kernel reports
//       idle ticks only for the calling core, so one tiny sampler thread is pinned to each core;
//       it wakes once per second at high priority, reads two counters and sleeps.
//  GPU: NVGPU_GPU_IOCTL_PMU_GET_GPU_LOAD on /dev/nvhost-ctrl-gpu (per mille), as system overlays
//       read it; -1 when the service refuses it.
//  RAM: live process RAM (non-heap mapped memory + newlib sbrk(0) high-water mark) in O(1),
//       with zero __malloc_lock contention.
#pragma once
#include <switch.h>
#include <atomic>
#include <cstdint>
#include <unistd.h>

extern "C" {
extern char* fake_heap_start;
extern char* fake_heap_end;
}

namespace fb {
class SystemLoad {
public:
    static constexpr unsigned cores = 3;
    // Starts the core samplers and opens the GPU load device; safe to call once.
    void start() {
        if (running_.exchange(true)) return;
        for (unsigned core = 0; core < cores; ++core) {
            slots_[core].owner = this; slots_[core].core = core;
            if (R_FAILED(threadCreate(&slots_[core].thread, sample_core, &slots_[core], nullptr, 0x2000, 0x20, int(core))) ||
                R_FAILED(threadStart(&slots_[core].thread))) { slots_[core].created = false; continue; }
            slots_[core].created = true;
        }
        if (R_SUCCEEDED(nvInitialize())) {
            nv_ready_ = true;
            u32 fd = 0;
            if (R_SUCCEEDED(nvOpen(&fd, "/dev/nvhost-ctrl-gpu"))) { gpu_fd_ = int(fd); }
        }
    }
    void stop() {
        if (!running_.exchange(false)) return;
        for (auto& s : slots_) if (s.created) { threadWaitForExit(&s.thread); threadClose(&s.thread); s.created = false; }
        if (gpu_fd_ >= 0) { nvClose(u32(gpu_fd_)); gpu_fd_ = -1; }
        if (nv_ready_) { nvExit(); nv_ready_ = false; }
    }
    ~SystemLoad() { stop(); }
    // Percent per core, -1 when unknown.
    int cpu(unsigned core) const { return core < cores ? slots_[core].percent.load(std::memory_order_relaxed) : -1; }
    // Percent of the GPU, -1 when unknown. Updated once per second by the core-0 sampler thread
    // so callers in retrace never block on nvIoctl.
    int gpu() const { return gpu_percent_.load(std::memory_order_relaxed); }
    // Instantaneous O(1) RAM query (zero __malloc_lock contention; mallinfo() walked 370+ MiB of heap
    // every 2 s and stalled all 3 cores for 120-160 ms, while raw UsedMemorySize shows the full 3.1 GiB
    // reserved heap arena). sbrk(0) - fake_heap_start gives actual allocated heap high-water mark in <50 ns.
    static void memory(std::uint64_t& used, std::uint64_t& total) {
        used = total = 0;
        u64 used_mem = 0, total_mem = 0;
        svcGetInfo(&used_mem, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
        svcGetInfo(&total_mem, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
        total = total_mem;
        const auto hs = reinterpret_cast<std::uintptr_t>(fake_heap_start);
        const auto he = reinterpret_cast<std::uintptr_t>(fake_heap_end);
        const auto cur = reinterpret_cast<std::uintptr_t>(sbrk(0));
        if (hs && he > hs && cur >= hs && cur <= he) {
            const std::uint64_t heap_arena = std::uint64_t(he - hs);
            const std::uint64_t heap_used = std::uint64_t(cur - hs);
            const std::uint64_t non_heap = used_mem > heap_arena ? (used_mem - heap_arena) : 0;
            used = non_heap + heap_used;
        } else {
            used = used_mem;
        }
    }
private:
    struct Slot {
        SystemLoad* owner = nullptr;
        unsigned core = 0;
        Thread thread{};
        bool created = false;
        std::atomic<int> percent{-1};
    };
    static void sample_core(void* arg) {
        auto& slot = *static_cast<Slot*>(arg);
        u64 last_idle = 0, last_tick = 0;
        bool primed = false;
        while (slot.owner->running_.load(std::memory_order_relaxed)) {
            u64 idle = 0;
            // The kernel accepts only the calling core here; the thread is pinned to slot.core.
            const bool ok = R_SUCCEEDED(svcGetInfo(&idle, InfoType_IdleTickCount, INVALID_HANDLE, u64(-1)));
            const u64 tick = armGetSystemTick();
            if (ok && primed && tick > last_tick) {
                const double busy = 1.0 - double(idle - last_idle) / double(tick - last_tick);
                const int pct = int(busy * 100.0 + 0.5);
                slot.percent.store(pct < 0 ? 0 : pct > 100 ? 100 : pct, std::memory_order_relaxed);
            } else if (!ok) slot.percent.store(-1, std::memory_order_relaxed);
            if (slot.core == 2 && slot.owner->gpu_fd_ >= 0) {
                u32 load = 0;
                const int gpct = R_SUCCEEDED(nvIoctl(u32(slot.owner->gpu_fd_), 0x80044715 /* NVGPU_GPU_IOCTL_PMU_GET_GPU_LOAD */, &load)) ? int(load / 10) : -1;
                slot.owner->gpu_percent_.store(gpct, std::memory_order_relaxed);
            }
            last_idle = idle; last_tick = tick; primed = ok;
            svcSleepThread(1000000000ll);
        }
    }
    std::atomic<bool> running_{false};
    Slot slots_[cores];
    bool nv_ready_ = false;
    int gpu_fd_ = -1;
    std::atomic<int> gpu_percent_{-1};
};
} // namespace fb
