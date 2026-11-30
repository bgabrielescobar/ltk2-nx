// Deferred EFB peeks (inserted into gx_portable.cpp by portable.py, inside gcrt's anonymous
// namespace, after PixelEngine `pe`).
//
// A live peek outside a token handler makes the guest, GX and GL threads wait for the GPU to
// finish everything queued (glReadPixels + buffer wait): the 0.8.3 console profile shows it in
// ~17% of guest, ~34% of GX and ~11% of GL samples during combat. With FB_DEFERRED_EFB=1 the
// rectangle the game peeked during a frame is snapshotted asynchronously at the next retrace
// (in FIFO order, after that frame's draws), and later peeks inside it read that readback:
// values are one frame old. Peeks outside the published rectangle, inside token handlers, or
// before a readback has arrived stay exact live reads. Unset (host captures, exact-efb-peeks.flag)
// nothing changes.
struct DeferredEfb {
    // Read once the frontend has set the environment (after static initialisation).
    bool on() { static const bool v = [] { const char* e = std::getenv("FB_DEFERRED_EFB"); return e && e[0] == '1'; }(); return v; }
    int ready = -1;                          // published snapshot read by peeks (guest thread)
    std::atomic<int> pending{-1};            // -2 requested, >=0 index from the GX thread, -1 none
    int x0 = 1, y0 = 1, x1 = 0, y1 = 0;      // peeked since the last request (x0 > x1: none)
    int px0 = 1, py0 = 1, px1 = 0, py1 = 0;  // the previous request's peeks, kept in the next one
    unsigned idle_frames = 0;
    std::atomic<std::uint64_t> hits{0}, misses{0}, requests{0}, refused{0}, in_handler{0}, total{0};
    void note(int x, int y) {
        if (x0 > x1) { x0 = x1 = x; y0 = y1 = y; return; }
        x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
    }
    // Guest thread: the requested snapshot becomes the published one once read back.
    void promote() {
        const int p = pending.load(std::memory_order_acquire);
        if (p == -2 || p == -1) return;
        if (p < -2) { pending.store(-1, std::memory_order_relaxed); return; }
        if (!backend->snapshot_ready(p)) return;
        if (ready >= 0) { const int old = ready; gx_post([old] { backend->release_snapshot(old); }); }
        ready = p;
        pending.store(-1, std::memory_order_relaxed);
    }
};
DeferredEfb deferred_efb;

bool deferred_efb_peek(bool depth, int x, int y, std::uint32_t& value) {
    auto& d = deferred_efb;
    d.total.fetch_add(1, std::memory_order_relaxed);
    if (pe.in_token_handler()) { d.in_handler.fetch_add(1, std::memory_order_relaxed); return false; }
    if (!d.on() || !worker) return false;
    d.note(x, y);
    d.promote();
    if (d.ready >= 0 && backend->peek_snapshot(d.ready, depth, x, y, value)) {
        d.hits.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    d.misses.fetch_add(1, std::memory_order_relaxed);
    return false;
}

} // namespace

// Guest thread, once per VI retrace: request the snapshot for what the last frame peeked.
void gx_efb_frame_end() {
    auto& d = deferred_efb;
    if (!d.on() || !worker) return;
    d.promote();
    if (d.x0 > d.x1) {
        // Nothing peeked lately: give the slot back after about a second.
        if (++d.idle_frames > 60 && d.ready >= 0 && d.pending.load() == -1) {
            const int old = d.ready;
            d.ready = -1;
            gx_post([old] { backend->release_snapshot(old); });
        }
        return;
    }
    d.idle_frames = 0;
    if (d.pending.load(std::memory_order_acquire) != -1) return;   // one readback in flight
    // 0.8.5 console log: with a 16-pixel margin around one frame's peeks, moving enemies still
    // missed (40-80 live peeks per 2 s in the slow intervals). Cover the last two frames' peeks
    // with a 64-pixel margin.
    constexpr int kMargin = 64;
    int ux0 = d.x0, uy0 = d.y0, ux1 = d.x1, uy1 = d.y1;
    if (d.px0 <= d.px1) { ux0 = std::min(ux0, d.px0); uy0 = std::min(uy0, d.py0); ux1 = std::max(ux1, d.px1); uy1 = std::max(uy1, d.py1); }
    d.px0 = d.x0; d.py0 = d.y0; d.px1 = d.x1; d.py1 = d.y1;
    const int x = std::max(0, ux0 - kMargin), y = std::max(0, uy0 - kMargin);
    const int w = ux1 + kMargin + 1 - x, h = uy1 + kMargin + 1 - y;
    d.x0 = 1; d.x1 = 0;
    d.pending.store(-2, std::memory_order_relaxed);
    d.requests.fetch_add(1, std::memory_order_relaxed);
    gx_post([x, y, w, h] {
        const int s = backend->snapshot(x, y, w, h);
        if (s < 0) deferred_efb.refused.fetch_add(1, std::memory_order_relaxed);
        deferred_efb.pending.store(s >= 0 ? s : -3, std::memory_order_release);
    });
}

namespace {
