// dkgl core: device, memory, submission, descriptor tables, EGL. See dkgl_internal.hpp.
#include "dkgl_context.hpp"

#include <switch.h>

#include <atomic>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace dkgl {
namespace {
constexpr uint32_t kCmdChunk = 4u << 20;          // command memory chunk (handed to deko3d)
// The GPU's command fetcher reads past the end of a chunk: the console faulted (Read) exactly at
// the end of the second 1 MiB chunk, every session. Zeroed mapped slack after each chunk.
constexpr uint32_t kCmdGuard = 64u << 10;
constexpr uint32_t kRingSize = 48u << 20;         // transient uploads
constexpr uint32_t kImageDescriptors = 8192, kSamplerDescriptors = 1024;
constexpr uint32_t kGuard = 64u << 10; // mapped slack after buffer blocks and the ring

struct Device {
    DkDevice device = nullptr;
    DkQueue queue = nullptr;
    DkCmdBuf cmd = nullptr;
    // Command memory chunks: reusable once their last submission completed.
    struct Chunk { DkMemBlock mem; uint64_t seq; };
    std::vector<Chunk> chunks;
    int active_chunk = -1;
    // Submissions.
    uint64_t submitted = 0, completed = 0;
    std::deque<std::pair<uint64_t, DkFence>> fences;
    // Deferred frees.
    std::deque<std::pair<uint64_t, std::pair<Heap*, Alloc>>> releases;
    // Transient ring.
    DkMemBlock ring = nullptr;
    uint32_t ring_head = 0, ring_tail = 0;
    bool ring_full_wrap = false;
    std::deque<std::pair<uint64_t, uint32_t>> ring_marks; // (submission, end offset)
    uint32_t ring_since_flush_start = 0;
    // Descriptors.
    DkMemBlock descriptors = nullptr; // images then samplers
    uint32_t next_image_descriptor = 1; // 0 reserved
    std::deque<std::pair<uint64_t, uint32_t>> free_image_descriptors; // (recording that freed it, slot)
    // Thread that made the context current (GL is single-threaded; deko3d command buffers are not
    // thread-safe: a second thread recording corrupts the command stream).
    std::thread::id owner;
    std::map<std::array<uint32_t, 11>, uint32_t> sampler_cache;
    bool descriptors_dirty = false;
    // EGL.
    uint32_t swap_interval = 1;
    bool initialized = false, context_created = false;
    DkSwapchain swapchain = nullptr;
    static constexpr unsigned kSwapImages = 3;
    std::array<DkImage, kSwapImages> swap_images{};
    Alloc swap_memory;
    NWindow* window = nullptr;
    bool want_depth = false;
    bool current = false;
    EGLint egl_error = EGL_SUCCESS;
};
Device g;
Context* g_context = nullptr;
} // namespace
uint64_t bind_epoch = 1;
namespace {

struct Stats {
    uint64_t window_start = 0, last_present = 0;
    uint32_t frames = 0, waits = 0, ring_waits = 0, flushes = 0;
    uint64_t wait_ticks = 0, max_wait = 0, acquire_ticks = 0, max_acquire = 0, max_frame = 0, max_flush = 0;
} stats;
inline uint64_t ticks_ms100(uint64_t t) { return armTicksToNs(t) / 100000; } // 0.1 ms units
void report_stats(uint64_t now) {
    if (!stats.window_start) { stats.window_start = now; return; }
    if (armTicksToNs(now - stats.window_start) < 2000000000ull) return;
    log("DKGL_PERF frames=%u max_frame_ms=%.1f waits=%u wait_ms=%.1f max_wait_ms=%.1f ring_waits=%u acquire_ms=%.1f max_acquire_ms=%.1f flushes=%u max_flush_ms=%.1f\n",
        stats.frames, ticks_ms100(stats.max_frame) / 10.0, stats.waits, ticks_ms100(stats.wait_ticks) / 10.0, ticks_ms100(stats.max_wait) / 10.0,
        stats.ring_waits, ticks_ms100(stats.acquire_ticks) / 10.0, ticks_ms100(stats.max_acquire) / 10.0, stats.flushes, ticks_ms100(stats.max_flush) / 10.0);
    const uint64_t last = stats.last_present;
    stats = {};
    stats.window_start = now;
    stats.last_present = last;
}

void add_command_memory(void*, DkCmdBuf cmd, size_t min) {
    if (min > kCmdChunk - 64) log("dkgl: command list larger than a chunk (%zu)\n", min);
    // A retired chunk whose submission completed, else a new one.
    for (unsigned i = 0; i < g.chunks.size(); ++i)
        if (int(i) != g.active_chunk && done(g.chunks[i].seq)) {
            g.active_chunk = int(i);
            g.chunks[i].seq = recording_seq();
            trace("cmdchunk", int64_t(i), int64_t(min));
            dkCmdBufAddMemory(cmd, g.chunks[i].mem, 0, kCmdChunk);
            return;
        }
    DkMemBlockMaker m;
    dkMemBlockMakerDefaults(&m, g.device, kCmdChunk + kCmdGuard);
    m.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_ZeroFillInit;
    g.chunks.push_back({dkMemBlockCreate(&m), recording_seq()});
    log("dkgl: memblock command gpu=0x%llx size=0x%x\n", (unsigned long long)dkMemBlockGetGpuAddr(g.chunks.back().mem), kCmdChunk);
    g.active_chunk = int(g.chunks.size() - 1);
    trace("cmdchunk_new", g.active_chunk, int64_t(min));
    dkCmdBufAddMemory(cmd, g.chunks.back().mem, 0, kCmdChunk);
}

struct TraceEntry { const char* what; int64_t a, b, c, d; uint64_t seq; };
std::array<TraceEntry, 64> trace_ring{};
unsigned trace_at = 0;

void dump_trace() {
    log("dkgl: last operations (oldest first):\n");
    for (unsigned i = 0; i < trace_ring.size(); ++i) {
        const auto& t = trace_ring[(trace_at + i) % trace_ring.size()];
        if (t.what) log("  #%llu %s %lld %lld %lld %lld\n", (unsigned long long)t.seq, t.what, (long long)t.a, (long long)t.b, (long long)t.c, (long long)t.d);
    }
    std::fflush(stdout);
}

void debug_callback(void*, const char* context, DkResult result, const char* message) {
    static unsigned reported = 0;
    if (reported++ < 32) {
        log("dkgl: deko3d %s result=%d %s\n", context ? context : "", int(result), message ? message : "");
        if (message && std::strstr(message, "entered error state")) dump_trace();
        std::fflush(stdout);
    }
}

void process_releases() {
    while (!g.releases.empty() && done(g.releases.front().first)) {
        g.releases.front().second.first->free(g.releases.front().second.second);
        g.releases.pop_front();
    }
}

bool create_device() {
    if (g.device) return true;
    DkDeviceMaker dm;
    dkDeviceMakerDefaults(&dm);
    // GL's conventions exactly: lower-left window origin (row 0 = bottom, GL's winding) and -1..1 depth.
    dm.flags = DkDeviceFlags_DepthMinusOneToOne | DkDeviceFlags_OriginLowerLeft;
    dm.cbDebug = debug_callback;
    g.device = dkDeviceCreate(&dm);
    if (!g.device) return false;
    DkQueueMaker qm;
    dkQueueMakerDefaults(&qm, g.device);
    qm.flags = DkQueueFlags_Graphics | DkQueueFlags_Compute | DkQueueFlags_HighPrio;
    qm.commandMemorySize = 4u << 20;
    qm.flushThreshold = 256u << 10;
    g.queue = dkQueueCreate(&qm);
    DkCmdBufMaker cm;
    dkCmdBufMakerDefaults(&cm, g.device);
    cm.cbAddMem = add_command_memory;
    g.cmd = dkCmdBufCreate(&cm);
    DkMemBlockMaker m;
    dkMemBlockMakerDefaults(&m, g.device, kRingSize + kGuard);
    m.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    g.ring = dkMemBlockCreate(&m);
    log("dkgl: memblock ring gpu=0x%llx size=0x%x\n", (unsigned long long)dkMemBlockGetGpuAddr(g.ring), kRingSize + kGuard);
    const uint32_t descriptor_bytes = (kImageDescriptors + kSamplerDescriptors) * 32;
    dkMemBlockMakerDefaults(&m, g.device, (descriptor_bytes + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1));
    m.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_ZeroFillInit;
    g.descriptors = dkMemBlockCreate(&m);
    log("dkgl: memblock descriptors gpu=0x%llx\n", (unsigned long long)dkMemBlockGetGpuAddr(g.descriptors));
    g.descriptors_dirty = true;
    log("dkgl: device ready (ring %u MiB, %u image / %u sampler descriptors)\n", kRingSize >> 20, kImageDescriptors, kSamplerDescriptors);
    return true;
}
} // namespace

void trace(const char* what, int64_t a, int64_t b, int64_t c, int64_t d) {
    trace_ring[trace_at] = {what, a, b, c, d, recording_seq()};
    trace_at = (trace_at + 1) % trace_ring.size();
}

void log(const char* fmt, ...) {
    // 0.8.37: write atomically into buffered stdout (flushed asynchronously by log_flush_thread).
    // Previously vfprintf(stderr) was unbuffered on Switch newlib and issued ~150 synchronous
    // fsFileWrite SD IPC calls per DKGL_PERF line on Core 2, stalling presentation 115-143 ms every 2 s.
    static const bool sync_stderr = [] {
        const char* e = std::getenv("DKGL_SYNC_LOG");
        return e && e[0] == '1';
    }();
    char buf[1024];
    va_list a;
    va_start(a, fmt);
    const int n = std::vsnprintf(buf, sizeof buf, fmt, a);
    va_end(a);
    if (n <= 0) return;
    const size_t len = size_t(n) < sizeof buf ? size_t(n) : sizeof buf - 1;
    if (sync_stderr) {
        std::fwrite(buf, 1, len, stderr);
        std::fflush(stderr);
    } else {
        std::fwrite(buf, 1, len, stdout);
    }
}

namespace {
uintptr_t module_offset(const void* p) {
    MemoryInfo mi{};
    u32 pi = 0;
    if (R_FAILED(svcQueryMemory(&mi, &pi, reinterpret_cast<uintptr_t>(p)))) return reinterpret_cast<uintptr_t>(p);
    return reinterpret_cast<uintptr_t>(p) - uintptr_t(mi.addr);
}
std::atomic<unsigned> foreign_calls{0};
thread_local bool tl_is_owner = false;
__attribute__((noinline)) void check_thread_slow(const void* caller) {
    const auto self = std::this_thread::get_id();
    if (g.owner == self) { tl_is_owner = true; return; }
    if (g.owner == std::thread::id()) { // setup before eglMakeCurrent: harmless, logged briefly
        static std::atomic<unsigned> unowned{0};
        if (unowned.fetch_add(1, std::memory_order_relaxed) < 4)
            log("dkgl: GL call with no current context (caller text+0x%lx)\n", (unsigned long)module_offset(caller));
        return;
    }
    const unsigned n = foreign_calls.fetch_add(1, std::memory_order_relaxed);
    if (n < 24 || (n & (n - 1)) == 0)
        log("dkgl: GL call from a thread without the context (call %u, caller text+0x%lx)\n", n + 1,
            (unsigned long)module_offset(caller));
}
inline void check_thread(const void* caller) {
    if (__builtin_expect(tl_is_owner, 1)) return;
    check_thread_slow(caller);
}
} // namespace

Context& ctx() { check_thread(__builtin_return_address(0)); return *g_context; }
void mark_draw_target_dirty() { if (g_context) g_context->bound_target_generation = ~0u; }

// ---------- heaps ----------
Alloc Heap::alloc(uint32_t size, uint32_t align) {
    size = (size + 255) & ~255u;
    if (align < 256) align = 256;
    for (int pass = 0; pass < 2; ++pass) {
        for (auto& b : blocks_)
            for (auto it = b.free.begin(); it != b.free.end(); ++it) {
                const uint32_t start = (it->first + align - 1) & ~(align - 1);
                if (start + size > it->first + it->second) continue;
                const uint32_t free_start = it->first, free_size = it->second;
                b.free.erase(it);
                if (start > free_start) b.free[free_start] = start - free_start;
                if (start + size < free_start + free_size) b.free[start + size] = free_start + free_size - (start + size);
                Alloc a;
                a.block = b.mem; a.offset = start; a.size = size;
                a.cpu = (flags_ & DkMemBlockFlags_CpuAccessMask) ? static_cast<uint8_t*>(dkMemBlockGetCpuAddr(b.mem)) + start : nullptr;
                a.gpu = dkMemBlockGetGpuAddr(b.mem) + start;
                return a;
            }
        if (pass == 0) {
            process_releases();
            const uint32_t bytes = std::max(block_size_, (size + align + DK_MEMBLOCK_ALIGNMENT) & ~(DK_MEMBLOCK_ALIGNMENT - 1));
            const uint32_t usable = bytes;
            DkMemBlockMaker m;
            dkMemBlockMakerDefaults(&m, g.device, bytes);
            m.flags = flags_;
            if (!(flags_ & DkMemBlockFlags_Image)) m.size = usable + kGuard;
            DkMemBlock mem = dkMemBlockCreate(&m);
            if (!mem) { log("dkgl: out of GPU memory (%u bytes)\n", bytes); return {}; }
            blocks_.push_back({mem, usable, {{0u, usable}}});
            log("dkgl: memblock %s gpu=0x%llx size=0x%x\n", (flags_ & DkMemBlockFlags_Image) ? "image" : "buffer",
                (unsigned long long)dkMemBlockGetGpuAddr(mem), unsigned(m.size));
        }
    }
    return {};
}

void Heap::free(const Alloc& a) {
    for (auto& b : blocks_) {
        if (b.mem != a.block) continue;
        uint32_t start = a.offset, size = a.size;
        auto next = b.free.lower_bound(start);
        if (next != b.free.end() && start + size == next->first) { size += next->second; next = b.free.erase(next); }
        if (next != b.free.begin()) {
            auto prev = std::prev(next);
            if (prev->first + prev->second == start) { prev->second += size; return; }
        }
        b.free[start] = size;
        return;
    }
}

void Heap::destroy_all() {
    for (auto& b : blocks_) {
        if (b.mem) dkMemBlockDestroy(b.mem);
    }
    blocks_.clear();
}

void release_later(Heap& heap, const Alloc& a) {
    if (a) g.releases.push_back({recording_seq(), {&heap, a}});
}

// ---------- submission ----------
DkCmdBuf cmd() { check_thread(__builtin_return_address(0)); return g.cmd; }
uint64_t recording_seq() { return g.submitted + 1; }

bool done(uint64_t seq) {
    if (seq <= g.completed) return true;
    if (seq > g.submitted) return false;
    while (!g.fences.empty() && dkFenceWait(&g.fences.front().second, 0) == DkResult_Success) {
        g.completed = g.fences.front().first;
        g.fences.pop_front();
    }
    return seq <= g.completed;
}

uint64_t flush() {
    const uint64_t seq = recording_seq();
    // A GPU fault leaves the queue in an error state and the next submission aborts the program
    // (0.8.32 crash reports: DkResult_Fail at a flush): log what was drawn before it.
    if (dkQueueIsInErrorState(g.queue)) {
        static bool reported = false;
        if (!reported) {
            reported = true;
            log("dkgl: GPU queue fault detected before submission %llu (completed %llu)\n", (unsigned long long)seq, (unsigned long long)g.completed);
            dump_trace();
        }
    }
    trace("flush", int64_t(seq));
    const uint64_t flush_start = armGetSystemTick();
    DkCmdList list = dkCmdBufFinishList(g.cmd);
    dkQueueSubmitCommands(g.queue, list);
    DkFence fence{};
    dkQueueSignalFence(g.queue, &fence, true);
    dkQueueFlush(g.queue);
    ++stats.flushes;
    ++bind_epoch;
    stats.max_flush = std::max(stats.max_flush, armGetSystemTick() - flush_start);
    g.fences.push_back({seq, fence});
    g.submitted = seq;
    if (g.active_chunk >= 0) g.chunks[g.active_chunk].seq = seq + 1; // keeps recording into it
    g.ring_marks.push_back({seq, g.ring_head});
    process_releases();
    return seq;
}

void wait(uint64_t seq) {
    if (seq > g.submitted) flush();
    if (done(seq)) return;
    const uint64_t start = armGetSystemTick();
    while (!done(seq)) {
        if (g.fences.empty()) break;
        dkFenceWait(&g.fences.front().second, -1);
    }
    const uint64_t t = armGetSystemTick() - start;
    ++stats.waits;
    stats.wait_ticks += t;
    stats.max_wait = std::max(stats.max_wait, t);
}

void finish() {
    flush();
    dkQueueWaitIdle(g.queue);
    done(g.submitted);
    g.completed = g.submitted;
    g.fences.clear();
    process_releases();
}

Alloc transient(uint32_t size, uint32_t align) {
    if (align < 16) align = 16;
    size = (size + 15) & ~15u;
    if (size > kRingSize / 2) { log("dkgl: transient upload too large (%u)\n", size); return {}; }
    for (int attempt = 0; attempt < 64; ++attempt) {
        // Reclaim completed regions.
        while (!g.ring_marks.empty() && done(g.ring_marks.front().first)) {
            g.ring_tail = g.ring_marks.front().second;
            g.ring_marks.pop_front();
        }
        const bool empty = g.ring_marks.empty() && g.ring_tail == g.ring_head && !g.ring_full_wrap;
        uint32_t start = (g.ring_head + align - 1) & ~(align - 1);
        bool fits = false;
        if (empty) { fits = start + size <= kRingSize; if (!fits) { start = 0; fits = true; } }
        else if (g.ring_head >= g.ring_tail) {
            if (start + size <= kRingSize) fits = true;
            else if (size < g.ring_tail) { start = 0; fits = true; }
        } else fits = start + size < g.ring_tail;
        if (fits) {
            g.ring_head = start + size;
            Alloc a;
            a.block = g.ring; a.offset = start; a.size = size;
            a.cpu = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(g.ring)) + start;
            a.gpu = dkMemBlockGetGpuAddr(g.ring) + start;
            return a;
        }
        // Full: wait for the oldest submission (flushing what is recorded first).
        ++stats.ring_waits;
        if (g.ring_marks.empty()) flush();
        else wait(g.ring_marks.front().first);
    }
    log("dkgl: transient ring exhausted\n");
    return {};
}

// ---------- descriptors ----------
uint32_t new_image_descriptor() {
    if (!g.free_image_descriptors.empty() && done(g.free_image_descriptors.front().first)) {
        const uint32_t s = g.free_image_descriptors.front().second;
        g.free_image_descriptors.pop_front();
        return s;
    }
    if (g.next_image_descriptor >= kImageDescriptors) { log("dkgl: image descriptors exhausted\n"); return 0; }
    return g.next_image_descriptor++;
}

void write_image_descriptor(Texture& t) {
    if (!t.descriptor) t.descriptor = new_image_descriptor();
    DkImageView v;
    dkImageViewDefaults(&v, &t.image);
    auto* d = static_cast<DkImageDescriptor*>(dkMemBlockGetCpuAddr(g.descriptors)) + t.descriptor;
    dkImageDescriptorInitialize(d, &v, false, false);
    g.descriptors_dirty = true;
}

void free_image_descriptor_later(uint32_t slot) {
    // Reused once the GPU no longer reads it (simple: after the next completed flush).
    if (slot) g.free_image_descriptors.push_back({recording_seq(), slot});
}

// The key lists the fields one by one: the raw struct has uninitialised padding (0.8.32 console
// run: every draw looked new, 4295 "exhausted" log lines per session and ~1 FPS from the logging).
// A full table recycles the least recently used slot whose last submission completed.
// 2026-11-30 console: the snprintf key (per texture, per draw) cost GL-thread time in heavy areas;
// the same fields as raw integers / float bits.
std::vector<std::pair<std::array<uint32_t, 11>, uint64_t>> sampler_slots; // key, last use
uint32_t sampler_descriptor(const DkSampler& s) {
    auto bits = [](float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; };
    const std::array<uint32_t, 11> k = {uint32_t(s.minFilter), uint32_t(s.magFilter), uint32_t(s.mipFilter),
                                        uint32_t(s.wrapMode[0]), uint32_t(s.wrapMode[1]), uint32_t(s.wrapMode[2]),
                                        bits(s.lodClampMin), bits(s.lodClampMax), bits(s.lodBias), bits(s.maxAnisotropy), bits(s.lodSnap)};
    auto it = g.sampler_cache.find(k);
    if (it != g.sampler_cache.end()) { sampler_slots[it->second].second = recording_seq(); return it->second; }
    uint32_t slot;
    if (sampler_slots.size() < kSamplerDescriptors) {
        slot = uint32_t(sampler_slots.size());
        sampler_slots.push_back({k, recording_seq()});
    } else {
        slot = 0;
        uint64_t oldest = ~uint64_t(0);
        for (uint32_t i = 0; i < sampler_slots.size(); ++i)
            if (sampler_slots[i].second < oldest) { oldest = sampler_slots[i].second; slot = i; }
        if (!done(oldest)) wait(oldest);
        g.sampler_cache.erase(sampler_slots[slot].first);
        sampler_slots[slot] = {k, recording_seq()};
        static unsigned recycled = 0;
        if (++recycled == 1 || recycled % 1000 == 0) log("dkgl: sampler descriptors recycled %u times\n", recycled);
    }
    auto* d = reinterpret_cast<DkSamplerDescriptor*>(static_cast<uint8_t*>(dkMemBlockGetCpuAddr(g.descriptors)) + kImageDescriptors * 32) + slot;
    dkSamplerDescriptorInitialize(d, &s);
    g.sampler_cache[k] = slot;
    g.descriptors_dirty = true;
    return slot;
}

void bind_descriptor_sets() {
    if (!g.descriptors_dirty) return;
    const DkGpuAddr base = dkMemBlockGetGpuAddr(g.descriptors);
    dkCmdBufBindImageDescriptorSet(g.cmd, base, kImageDescriptors);
    dkCmdBufBindSamplerDescriptorSet(g.cmd, base + kImageDescriptors * 32, kSamplerDescriptors);
    dkCmdBufBarrier(g.cmd, DkBarrier_None, DkInvalidateFlags_Descriptors);
    g.descriptors_dirty = false;
}

DkDevice device() { return g.device; }

// ---------- default framebuffer / swapchain ----------
Heap& image_heap();
void create_texture_storage(Texture& t, GLenum internal, uint32_t w, uint32_t h, uint32_t levels);
void destroy_texture_storage(Texture& t);

Texture* default_color() { return g_context ? g_context->back_color.get() : nullptr; }
Texture* default_depth() { return g_context ? g_context->back_depth.get() : nullptr; }

namespace {
bool create_window_surface(NWindow* win) {
    u32 w = 0, h = 0;
    if (R_FAILED(nwindowGetDimensions(win, &w, &h)) || !w || !h) { w = 1280; h = 720; }
    DkImageLayoutMaker lm;
    dkImageLayoutMakerDefaults(&lm, g.device);
    lm.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_Usage2DEngine;
    lm.format = DkImageFormat_RGBA8_Unorm;
    lm.dimensions[0] = w; lm.dimensions[1] = h;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &lm);
    const uint32_t align = dkImageLayoutGetAlignment(&layout);
    const uint32_t size = uint32_t((dkImageLayoutGetSize(&layout) + align - 1) & ~uint64_t(align - 1));
    g.swap_memory = image_heap().alloc(size * Device::kSwapImages, align);
    if (!g.swap_memory) return false;
    DkImage const* images[Device::kSwapImages];
    for (unsigned i = 0; i < Device::kSwapImages; ++i) {
        dkImageInitialize(&g.swap_images[i], &layout, g.swap_memory.block, g.swap_memory.offset + i * size);
        images[i] = &g.swap_images[i];
    }
    DkSwapchainMaker sm;
    dkSwapchainMakerDefaults(&sm, g.device, win, images, Device::kSwapImages);
    g.swapchain = dkSwapchainCreate(&sm);
    if (g.swapchain && g.swap_interval != 1) dkSwapchainSetSwapInterval(g.swapchain, g.swap_interval);
    g.window = win;
    auto& c = ctx();
    c.back_color = std::make_unique<Texture>();
    create_texture_storage(*c.back_color, GL_RGBA8, w, h, 1);
    if (g.want_depth) {
        c.back_depth = std::make_unique<Texture>();
        create_texture_storage(*c.back_depth, GL_DEPTH24_STENCIL8, w, h, 1);
    }
    c.back_width = w; c.back_height = h;
    mark_draw_target_dirty();
    log("dkgl: window surface %ux%u depth=%d\n", w, h, int(g.want_depth));
    return g.swapchain != nullptr;
}

void destroy_window_surface() {
    if (g.queue && g.cmd) finish();
    if (g.swapchain) dkSwapchainDestroy(g.swapchain);
    g.swapchain = nullptr;
    if (g.swap_memory) image_heap().free(g.swap_memory);
    g.swap_memory = {};
    if (g_context) {
        if (g_context->back_color) destroy_texture_storage(*g_context->back_color);
        if (g_context->back_depth) destroy_texture_storage(*g_context->back_depth);
        g_context->back_color.reset(); g_context->back_depth.reset();
    }
    mark_draw_target_dirty();
}

void destroy_device() {
    if (!g.device) return;
    if (g.swapchain) destroy_window_surface();
    else if (g.queue && g.cmd) finish();
    destroy_dummy_texture();
    delete g_context;
    g_context = nullptr;
    destroy_loaded_shaders();
    image_heap().destroy_all();
    buffer_heap().destroy_all();
    for (auto& ch : g.chunks) {
        if (ch.mem) dkMemBlockDestroy(ch.mem);
    }
    g.chunks.clear();
    if (g.ring) dkMemBlockDestroy(g.ring);
    if (g.descriptors) dkMemBlockDestroy(g.descriptors);
    if (g.cmd) dkCmdBufDestroy(g.cmd);
    if (g.queue) dkQueueDestroy(g.queue);
    dkDeviceDestroy(g.device);
    g = Device{};
    sampler_slots.clear();
    stats = Stats{};
    bind_epoch = 1;
}

void present() {
    if (!g.swapchain || !ctx().back_color) return;
    auto& c = ctx();
    const uint64_t acquire_start = armGetSystemTick();
    const int slot = dkQueueAcquireImage(g.queue, g.swapchain);
    const uint64_t acquired = armGetSystemTick();
    stats.acquire_ticks += acquired - acquire_start;
    stats.max_acquire = std::max(stats.max_acquire, acquired - acquire_start);
    if (stats.last_present) stats.max_frame = std::max(stats.max_frame, acquired - stats.last_present);
    stats.last_present = acquired;
    ++stats.frames;
    report_stats(acquired);
    DkImageView src = view_of(*c.back_color), dst;
    dkImageViewDefaults(&dst, &g.swap_images[slot]);
    DkImageRect r = {0, 0, 0, c.back_width, c.back_height, 1};
    dkCmdBufBarrier(g.cmd, DkBarrier_Fragments, 0);
    // With the lower-left origin row 0 is GL's bottom row; the swapchain shows row 0 at the top.
    // 0.8.32 console: with the lower-left origin no flip is needed either.
    dkCmdBufBlitImage(g.cmd, &src, &r, &dst, &r, DkBlitFlag_FilterNearest | DkBlitFlag_ModeBlit, 0);
    dkCmdBufBarrier(g.cmd, DkBarrier_Fragments, 0);
    flush();
    dkQueuePresentImage(g.queue, g.swapchain, slot);
    mark_draw_target_dirty();
}
} // namespace
} // namespace dkgl

using namespace dkgl;

// ---------- EGL ----------
extern "C" {
EGLDisplay eglGetDisplay(EGLNativeDisplayType) { return reinterpret_cast<EGLDisplay>(1); }
EGLDisplay eglGetPlatformDisplay(EGLenum, void*, const EGLAttrib*) { return reinterpret_cast<EGLDisplay>(1); }
EGLBoolean eglInitialize(EGLDisplay, EGLint* major, EGLint* minor) {
    if (major) *major = 1;
    if (minor) *minor = 5;
    if (!create_device()) { g.egl_error = EGL_NOT_INITIALIZED; return EGL_FALSE; }
    g.initialized = true;
    return EGL_TRUE;
}
EGLBoolean eglTerminate(EGLDisplay) { destroy_device(); return EGL_TRUE; }
EGLBoolean eglBindAPI(EGLenum api) { return api == EGL_OPENGL_ES_API; }
EGLint eglGetError() { const EGLint e = g.egl_error; g.egl_error = EGL_SUCCESS; return e; }
const char* eglQueryString(EGLDisplay, EGLint name) {
    switch (name) {
    case EGL_VENDOR: return "dkgl";
    case EGL_VERSION: return "1.5 dkgl";
    case EGL_CLIENT_APIS: return "OpenGL_ES";
    default: return "";
    }
}
EGLBoolean eglChooseConfig(EGLDisplay, const EGLint* attribs, EGLConfig* configs, EGLint size, EGLint* count) {
    bool depth = false;
    for (const EGLint* a = attribs; a && *a != EGL_NONE; a += 2)
        if (a[0] == EGL_DEPTH_SIZE && a[1] > 0) depth = true;
    g.want_depth = g.want_depth || depth;
    if (configs && size > 0) configs[0] = reinterpret_cast<EGLConfig>(1);
    if (count) *count = 1;
    return EGL_TRUE;
}
EGLSurface eglCreateWindowSurface(EGLDisplay, EGLConfig, EGLNativeWindowType win, const EGLint*) {
    if (!g_context) { g_context = new Context(); }
    if (g.swapchain) destroy_window_surface();
    if (!create_window_surface(reinterpret_cast<NWindow*>(win))) { g.egl_error = EGL_BAD_ALLOC; return EGL_NO_SURFACE; }
    return reinterpret_cast<EGLSurface>(g.swapchain);
}
EGLSurface eglCreatePbufferSurface(EGLDisplay, EGLConfig, const EGLint*) { g.egl_error = EGL_BAD_MATCH; return EGL_NO_SURFACE; }
EGLBoolean eglDestroySurface(EGLDisplay, EGLSurface s) {
    if (s && s == reinterpret_cast<EGLSurface>(g.swapchain)) destroy_window_surface();
    return EGL_TRUE;
}
EGLBoolean eglQuerySurface(EGLDisplay, EGLSurface, EGLint attribute, EGLint* value) {
    if (!value || !g_context) return EGL_FALSE;
    if (attribute == EGL_WIDTH) { *value = EGLint(ctx().back_width); return EGL_TRUE; }
    if (attribute == EGL_HEIGHT) { *value = EGLint(ctx().back_height); return EGL_TRUE; }
    return EGL_FALSE;
}
EGLContext eglCreateContext(EGLDisplay, EGLConfig, EGLContext share, const EGLint*) {
    // One context: shared contexts (shader builder threads) are refused, so the renderer links itself.
    if (share != EGL_NO_CONTEXT || g.context_created) { g.egl_error = EGL_BAD_MATCH; return EGL_NO_CONTEXT; }
    if (!g_context) g_context = new Context();
    g.context_created = true;
    return reinterpret_cast<EGLContext>(g_context);
}
EGLBoolean eglDestroyContext(EGLDisplay, EGLContext) { return EGL_TRUE; }
EGLBoolean eglMakeCurrent(EGLDisplay, EGLSurface draw, EGLSurface, EGLContext context) {
    // Per thread, as in EGL: releasing on a thread that does not hold the context changes nothing.
    const auto self = std::this_thread::get_id();
    if (context == EGL_NO_CONTEXT) {
        if (g.owner != self && g.owner != std::thread::id()) {
            log("dkgl: eglMakeCurrent(none) from a thread that does not hold the context (ignored)\n");
            return EGL_TRUE;
        }
        g.owner = std::thread::id();
        tl_is_owner = false;
    } else {
        if (g.owner != self && g.owner != std::thread::id()) log("dkgl: context taken by another thread while still current\n");
        g.owner = self;
        tl_is_owner = true;
    }
    g.current = context != EGL_NO_CONTEXT;
    if (g.current && draw != EGL_NO_SURFACE) mark_draw_target_dirty();
    return EGL_TRUE;
}
EGLContext eglGetCurrentContext() { return g.current ? reinterpret_cast<EGLContext>(g_context) : EGL_NO_CONTEXT; }
EGLDisplay eglGetCurrentDisplay() { return g.current ? reinterpret_cast<EGLDisplay>(1) : EGL_NO_DISPLAY; }
EGLBoolean eglQueryContext(EGLDisplay, EGLContext, EGLint attribute, EGLint* value) {
    if (value && attribute == EGL_CONFIG_ID) { *value = 1; return EGL_TRUE; }
    return EGL_FALSE;
}
EGLBoolean eglSwapBuffers(EGLDisplay, EGLSurface) { present(); return EGL_TRUE; }
EGLBoolean eglSwapInterval(EGLDisplay, EGLint interval) {
    const uint32_t clamped = interval < 0 ? 0u : uint32_t(interval);
    if (g.swap_interval != clamped) {
        g.swap_interval = clamped;
        if (g.swapchain) dkSwapchainSetSwapInterval(g.swapchain, clamped);
    }
    return EGL_TRUE;
}
// Referenced by SDL2 (its video subsystem is not used with dkgl); defined so Mesa's libEGL is not linked.
EGLBoolean eglGetConfigAttrib(EGLDisplay, EGLConfig, EGLint attribute, EGLint* value) {
    if (!value) return EGL_FALSE;
    switch (attribute) {
    case EGL_RED_SIZE: case EGL_GREEN_SIZE: case EGL_BLUE_SIZE: case EGL_ALPHA_SIZE: *value = 8; break;
    case EGL_DEPTH_SIZE: *value = 24; break;
    case EGL_STENCIL_SIZE: *value = 8; break;
    case EGL_CONFIG_ID: *value = 1; break;
    default: *value = 0; break;
    }
    return EGL_TRUE;
}
__eglMustCastToProperFunctionPointerType eglGetProcAddress(const char*) { return nullptr; }
EGLenum eglQueryAPI() { return EGL_OPENGL_ES_API; }
EGLBoolean eglWaitGL() { return EGL_TRUE; }
EGLBoolean eglWaitNative(EGLint) { return EGL_TRUE; }
} // extern "C"
