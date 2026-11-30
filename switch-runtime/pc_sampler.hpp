// On-console PC sampler. A helper thread briefly pauses each registered thread
// (svcSetThreadActivity), reads its PC/LR (svcGetThreadContext3) and resumes it.
// Threads: 0 guest (Core 0), 1 GX worker, 2 GL submission worker. Samples are image-relative
// offsets that map onto lostkingdoms2-switch.elf. For guest samples parked in a kernel wait,
// return addresses found on its stack are counted once per sample to name the waiter.
// Diagnostic only: it never changes guest state. no-profile.flag disables it.
#pragma once
#include <switch.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace fb {

class PcSampler {
public:
    static constexpr unsigned kThreads = 3;
    static constexpr const char* kNames[kThreads] = {"guest", "gx", "gl"};

    // Call on the guest thread. Interval in microseconds.
    bool start(unsigned interval_us, int core) {
        if (running_) return true;
        handles_[0].store(threadGetCurHandle());
        MemoryInfo mi{}; u32 pi = 0;
        if (R_FAILED(svcQueryMemory(&mi, &pi, reinterpret_cast<u64>(&anchor)))) return false;
        base_ = mi.addr;
        text_end_ = mi.addr + mi.size;
        interval_ns_ = u64(interval_us) * 1000ull;
        running_ = true;
        // Higher priority than the guest (0x2c) so the tick is on time; it sleeps between samples.
        if (R_FAILED(threadCreate(&thread_, entry, this, nullptr, 0x4000, 0x28, core))) { running_ = false; return false; }
        if (R_FAILED(threadStart(&thread_))) { threadClose(&thread_); running_ = false; return false; }
        return true;
    }
    // Call on a worker thread to include it (slot 1 = GX, 2 = GL).
    void register_current(unsigned slot) { if (slot < kThreads) handles_[slot].store(threadGetCurHandle()); }
    void stop() {
        if (!running_) return;
        running_ = false;
        threadWaitForExit(&thread_);
        threadClose(&thread_);
    }
    // Per thread: blocked share and top offsets since the last call. One log line each.
    template <class Log> void report(Log&& log, unsigned top, bool reset_window) {
        for (unsigned t = 0; t < kThreads; ++t) {
            auto& s = per_[t];
            std::vector<std::pair<u32, u32>> v;
            u64 window = 0;
            for (unsigned i = 0; i < kSlots; ++i) {
                const u32 c = s.window[i].load(std::memory_order_relaxed);
                if (!c) continue;
                v.push_back({c, s.keys[i].load(std::memory_order_relaxed) - 1});
                window += c;
            }
            const u64 waits = s.window_waits.load(), locks = s.window_locks.load(), ipc = s.window_ipc.load();
            log("PROF_THREAD name=%s registered=%d samples=%llu cond_wait=%.1f%% lock_wait=%.1f%% ipc=%.1f%% other_wait=%.1f%% failed=%llu last_rc=%x\n",
                kNames[t], handles_[t].load() != 0, (unsigned long long)window,
                window ? 100.0 * waits / window : 0.0, window ? 100.0 * locks / window : 0.0, window ? 100.0 * ipc / window : 0.0,
                window ? 100.0 * s.window_other.load() / window : 0.0, (unsigned long long)s.failed.load(), s.last_rc.load());
            std::sort(v.rbegin(), v.rend());
            for (unsigned i = 0; i < std::min<std::size_t>(top, v.size()); ++i)
                log("PROF_TOP thread=%s off=%06x n=%u pct=%.1f\n", kNames[t], v[i].second, v[i].first, window ? 100.0 * v[i].first / window : 0.0);
            if (reset_window) {
                for (auto& w : s.window) w.store(0, std::memory_order_relaxed);
                s.window_waits = 0; s.window_locks = 0; s.window_ipc = 0; s.window_other = 0;
            }
        }
    }
    // Full cumulative tables, for offline symbolisation.
    bool dump(const char* path) {
        FILE* f = std::fopen(path, "w");
        if (!f) return false;
        std::fprintf(f, "# lostkingdoms2 pc sampler 2: kind thread offset count (offsets relative to image base)\n");
        for (unsigned t = 0; t < kThreads; ++t) {
            auto& s = per_[t];
            for (unsigned i = 0; i < kSlots; ++i)
                if (const u32 c = s.total[i].load()) std::fprintf(f, "pc %s %06x %u\n", kNames[t], s.keys[i].load() - 1, c);
            for (unsigned i = 0; i < kSlots; ++i)
                if (const u32 c = s.lr_total[i].load()) std::fprintf(f, "lr %s %06x %u\n", kNames[t], s.lr_keys[i].load() - 1, c);
            for (unsigned i = 0; i < kSlots; ++i)
                if (const u32 c = s.stack_total[i].load()) std::fprintf(f, "waitstack %s %06x %u\n", kNames[t], s.stack_keys[i].load() - 1, c);
        }
        std::fclose(f);
        return true;
    }

private:
    static constexpr unsigned kSlots = 1u << 13;
    static constexpr unsigned kStackWords = 96;
    struct Tables {
        // keys hold offset+1 (0 = empty slot).
        std::atomic<u32> keys[kSlots]{}, total[kSlots]{}, window[kSlots]{};
        std::atomic<u32> lr_keys[kSlots]{}, lr_total[kSlots]{};
        std::atomic<u32> stack_keys[kSlots]{}, stack_total[kSlots]{};
        std::atomic<u64> window_waits{0}, window_locks{0}, window_ipc{0}, window_other{0}, failed{0};
        std::atomic<u32> last_rc{0};
    };
    static void anchor() {}
    static void entry(void* self) { static_cast<PcSampler*>(self)->loop(); }
    static void add(std::atomic<u32>* keys, std::atomic<u32>* counts, std::atomic<u32>* window, u32 key) {
        u32 h = (key * 2654435761u) & (kSlots - 1);
        for (unsigned probe = 0; probe < 64; ++probe, h = (h + 1) & (kSlots - 1)) {
            const u32 k = keys[h].load(std::memory_order_relaxed);
            if (k == key + 1 || k == 0) {
                if (k == 0) keys[h].store(key + 1, std::memory_order_relaxed);
                counts[h].fetch_add(1, std::memory_order_relaxed);
                if (window) window[h].fetch_add(1, std::memory_order_relaxed);
                return;
            }
        }
    }
    static bool at(u64 pc, void* fn) { const u64 a = reinterpret_cast<u64>(fn); return pc >= a && pc < a + 8; }
    void sample(unsigned t, Handle h) {
        auto& s = per_[t];
        Result rc = svcSetThreadActivity(h, ThreadActivity_Paused);
        if (R_FAILED(rc)) { s.failed.fetch_add(1); s.last_rc.store(rc); return; }
        ThreadContext ctx{};
        rc = svcGetThreadContext3(&ctx, h);
        // Read return-address candidates while the thread is still paused.
        u64 stack[kStackWords];
        unsigned words = 0;
        // IPC too (0.8.6): names who issues SD/file service requests from the guest thread.
        const bool waiting = R_SUCCEEDED(rc) && (at(ctx.pc.x, (void*)&svcWaitProcessWideKeyAtomic) || at(ctx.pc.x, (void*)&svcArbitrateLock) ||
                                                 at(ctx.pc.x, (void*)&svcWaitSynchronization) || at(ctx.pc.x, (void*)&svcSleepThread) ||
                                                 at(ctx.pc.x, (void*)&svcSendSyncRequest));
        if (waiting) {
            MemoryInfo mi{}; u32 pi = 0;
            if (R_SUCCEEDED(svcQueryMemory(&mi, &pi, ctx.sp)) && (mi.perm & Perm_R)) {
                const u64 end = mi.addr + mi.size;
                words = unsigned(std::min<u64>(kStackWords, (end - ctx.sp) / 8));
                const u64* sp = reinterpret_cast<const u64*>(ctx.sp);
                for (unsigned i = 0; i < words; ++i) stack[i] = sp[i];
            }
        }
        svcSetThreadActivity(h, ThreadActivity_Runnable);
        if (R_FAILED(rc)) { s.failed.fetch_add(1); s.last_rc.store(rc); return; }
        const u64 pc = ctx.pc.x, lr = ctx.lr;
        if (at(pc, (void*)&svcWaitProcessWideKeyAtomic)) s.window_waits.fetch_add(1);
        else if (at(pc, (void*)&svcArbitrateLock)) s.window_locks.fetch_add(1);
        else if (at(pc, (void*)&svcSendSyncRequest)) s.window_ipc.fetch_add(1);
        else if (at(pc, (void*)&svcWaitSynchronization) || at(pc, (void*)&svcSleepThread)) s.window_other.fetch_add(1);
        if (pc < base_ || pc >= text_end_) return;
        add(s.keys, s.total, s.window, u32(pc - base_));
        if (lr >= base_ && lr < text_end_) add(s.lr_keys, s.lr_total, nullptr, u32(lr - base_));
        u32 seen[kStackWords]; unsigned n = 0;
        for (unsigned i = 0; i < words; ++i) {
            const u64 a = stack[i];
            if (a < base_ || a >= text_end_ || (a & 3)) continue;
            const u32 off = u32(a - base_);
            if (std::find(seen, seen + n, off) != seen + n) continue;
            seen[n++] = off;
            add(s.stack_keys, s.stack_total, nullptr, off);
        }
    }
    void loop() {
        while (running_) {
            svcSleepThread(interval_ns_);
            for (unsigned t = 0; t < kThreads; ++t)
                if (const Handle h = handles_[t].load()) sample(t, h);
        }
    }
    Thread thread_{};
    std::atomic<Handle> handles_[kThreads]{};
    u64 base_ = 0, text_end_ = 0, interval_ns_ = 0;
    std::atomic<bool> running_{false};
    Tables per_[kThreads];
};

} // namespace fb
