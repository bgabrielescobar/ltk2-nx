// System load for the FPS overlay and SYS_LOAD log lines (0.8.24). Game-independent.
//  CPU: per application core (0-2), 1 - idle ticks / elapsed ticks over ~1 s. The kernel reports
//       idle ticks only for the calling core, so one tiny sampler thread is pinned to each core;
//       it wakes once per second at high priority, reads two counters and sleeps.
//  GPU: NVGPU_GPU_IOCTL_PMU_GET_GPU_LOAD on /dev/nvhost-ctrl-gpu (per mille), as system overlays
//       read it; -1 when the service refuses it.
//  RAM: this process's used / total memory (svcGetInfo UsedMemorySize / TotalMemorySize).
#pragma once
#include <switch.h>
#include <atomic>
#include <malloc.h>
#include <cstdint>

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
    // Percent of the GPU, -1 when unknown. Reads the device (call at most a few times per second).
    int gpu() {
        if (gpu_fd_ < 0) return -1;
        u32 load = 0;
        if (R_FAILED(nvIoctl(u32(gpu_fd_), 0x80044715 /* NVGPU_GPU_IOCTL_PMU_GET_GPU_LOAD */, &load))) return -1;
        return int(load / 10);
    }
    // used: bytes allocated from the heap (malloc, including Mesa/nvmap buffers and the game's
    // emulated RAM); total: memory the process may use. 0.8.24 read UsedMemorySize, which on a
    // homebrew application is the whole heap libnx reserves at start (3185 of 3189 MiB).
    static void memory(std::uint64_t& used, std::uint64_t& total) {
        used = total = 0;
        const struct mallinfo info = mallinfo();
        used = std::uint64_t(info.uordblks);
        svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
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
            last_idle = idle; last_tick = tick; primed = ok;
            svcSleepThread(1000000000ll);
        }
    }
    std::atomic<bool> running_{false};
    Slot slots_[cores];
    bool nv_ready_ = false;
    int gpu_fd_ = -1;
};
} // namespace fb
