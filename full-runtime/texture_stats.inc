// Inserted into the private copy of Starlet's src/gx/gles/direct.cpp by prepare_gx.py (0.8.20).
// Measures where new textures cost time before moving any of it to the GPU:
// capture_texture (CPU decode to RGBA8, GX thread) per GX format, and the GL upload (GL thread).
#include <atomic>
#include <chrono>
#include <cstdint>
namespace fb_texture_stats {
struct Format { std::atomic<std::uint64_t> count{0}, us{0}, source_bytes{0}, rgba_bytes{0}; };
inline Format formats[16];
inline std::atomic<std::uint64_t> upload_count{0}, upload_us{0};
inline std::uint64_t now_us() {
    return std::uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
inline void decoded(unsigned format, std::uint64_t us, std::uint64_t source, std::uint64_t rgba) {
    auto& f = formats[format & 15];
    f.count.fetch_add(1, std::memory_order_relaxed); f.us.fetch_add(us, std::memory_order_relaxed);
    f.source_bytes.fetch_add(source, std::memory_order_relaxed); f.rgba_bytes.fetch_add(rgba, std::memory_order_relaxed);
}
inline void uploaded(std::uint64_t us) {
    upload_count.fetch_add(1, std::memory_order_relaxed); upload_us.fetch_add(us, std::memory_order_relaxed);
}
} // namespace fb_texture_stats
// out[0..15] per-format decode count, [16..31] decode us, [32..47] source bytes, [48..63] RGBA bytes,
// [64] uploads, [65] upload us. Cumulative; callers print deltas.
extern "C" void fb_gx_texture_stats(std::uint64_t* out) {
    using namespace fb_texture_stats;
    for (unsigned i = 0; i < 16; ++i) {
        out[i] = formats[i].count.load(std::memory_order_relaxed);
        out[16 + i] = formats[i].us.load(std::memory_order_relaxed);
        out[32 + i] = formats[i].source_bytes.load(std::memory_order_relaxed);
        out[48 + i] = formats[i].rgba_bytes.load(std::memory_order_relaxed);
    }
    out[64] = upload_count.load(std::memory_order_relaxed);
    out[65] = upload_us.load(std::memory_order_relaxed);
}
