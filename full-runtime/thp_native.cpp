// 0.8.25: THP video frames (Nintendo SDK motion JPEG) decoded natively instead of by the
// recompiled SDK decoder, which needs ~50 ms per 640x480 frame on the guest core (the logo movie
// played at 15-16 FPS). Reached through prepare_thp.py's wrapper of THPVideoDecode(file = r3,
// tileY = r4, tileU = r5, tileV = r6, work = r7) -> r3 (0 on success).
// FB_THP (host) / thp-*.flag (Switch) selects:
//   guest   the recompiled SDK decoder (reference)
//   native  this decoder (default once verified)
//   compare both: native into scratch buffers, guest into the real ones; THP_COMPARE lines
//   dump    guest, then writes input and outputs of some frames to FB_THP_DUMP for offline work
#include "gcrt/recomp.h"
#include "gcrt/runtime.hpp"
#include "memory_coherence.h"
#include "thp_decoder.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" void f_80146328_guest(gc_ctx* c);

namespace {
enum class Mode { guest, native, compare, dump };
Mode mode() {
    static const Mode m = [] {
        const char* e = std::getenv("FB_THP");
        if (e && !std::strcmp(e, "guest")) return Mode::guest;
        if (e && !std::strcmp(e, "compare")) return Mode::compare;
        if (e && !std::strcmp(e, "dump")) return Mode::dump;
        return Mode::native;
    }();
    return m;
}
std::atomic<std::uint64_t> frames{0}, native_ok{0}, native_failed{0}, compared{0}, mismatched{0}, worst{0};

// Guest RAM range [address, address + size) as host bytes, or nullptr outside MEM1.
std::uint8_t* guest(std::uint32_t address, std::size_t size) {
    const std::uint32_t physical = address & 0x3fffffffu;
    if (!size || physical >= FB_MEM1_BYTES || size > FB_MEM1_BYTES - physical) return nullptr;
    return gc_mem + physical; // bounded/portable memory: MEM1 at gc_mem + physical (see gc_ld32)
}

void dump_frame(const gc_ctx& c, unsigned index, const fb::ThpFrameInfo& info) {
    const char* dir = std::getenv("FB_THP_DUMP");
    if (!dir) return;
    auto write = [&](const char* kind, std::uint32_t address, std::size_t size) {
        const auto* p = guest(address, size);
        if (!p) return;
        const std::string path = std::string(dir) + "/frame" + std::to_string(index) + "." + kind;
        if (FILE* f = std::fopen(path.c_str(), "wb")) { std::fwrite(p, 1, size, f); std::fclose(f); }
    };
    write("thp", c.r[3], info.input_bytes);
    write("y", c.r[4], info.width * info.height);
    write("u", c.r[5], info.width * info.height / 4);
    write("v", c.r[6], info.width * info.height / 4);
}
} // namespace

extern "C" void fb_thp_video_decode(gc_ctx* c) {
    const unsigned index = unsigned(frames.fetch_add(1));
    const std::uint32_t file = c->r[3], tile_y = c->r[4], tile_u = c->r[5], tile_v = c->r[6];
    const Mode m = mode();
    fb::ThpFrameInfo info{};
    const std::uint8_t* input = guest(file, 4);
    const std::size_t available = input ? FB_MEM1_BYTES - (file & 0x3fffffffu) : 0;
    const bool parsed = input && fb::thp_frame_info(input, available, info);
    if (m == Mode::guest || !parsed) { f_80146328_guest(c); return; }
    const std::size_t luma = std::size_t(info.width) * info.height, chroma = luma / 4;
    std::uint8_t* out_y = guest(tile_y, luma);
    std::uint8_t* out_u = guest(tile_u, chroma);
    std::uint8_t* out_v = guest(tile_v, chroma);
    if (!out_y || !out_u || !out_v) { f_80146328_guest(c); return; }
    if (m == Mode::dump) {
        f_80146328_guest(c);
        if (index < 400 && index % 20 == 0) dump_frame(*c, index, info);
        return;
    }
    if (m == Mode::compare) {
        std::vector<std::uint8_t> y(luma), u(chroma), v(chroma);
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = fb::thp_decode(input, available, info, y.data(), u.data(), v.data());
        const auto t1 = std::chrono::steady_clock::now();
        f_80146328_guest(c);
        const auto t2 = std::chrono::steady_clock::now();
        std::size_t diff = 0, max_delta = 0;
        double sse = 0;
        auto check = [&](const std::uint8_t* a, const std::uint8_t* b, std::size_t n) {
            for (std::size_t i = 0; i < n; ++i) if (a[i] != b[i]) {
                const int d = std::abs(int(a[i]) - int(b[i]));
                ++diff; sse += double(d) * d; max_delta = std::max<std::size_t>(max_delta, std::size_t(d));
            }
        };
        check(y.data(), out_y, luma); check(u.data(), out_u, chroma); check(v.data(), out_v, chroma);
        ++compared; if (diff) ++mismatched;
        if (max_delta > worst) worst = max_delta;
        const double samples = double(luma + 2 * chroma);
        const double psnr = sse ? 10 * std::log10(255.0 * 255.0 * samples / sse) : 99.0;
        using us = std::chrono::microseconds;
        if (index < 4 || index % 50 == 0 || !ok)
            gcrt::log("THP_COMPARE frame=%u size=%ux%u ok=%d differing=%zu of %zu max_delta=%zu psnr_db=%.1f native_us=%lld guest_us=%lld\n",
                index, info.width, info.height, int(ok), diff, luma + 2 * chroma, max_delta, psnr,
                (long long)std::chrono::duration_cast<us>(t1 - t0).count(), (long long)std::chrono::duration_cast<us>(t2 - t1).count());
        return;
    }
    // Native: same writes the guest decoder makes, with the coherence hooks a guest store runs.
    fb_memory_cpu_touch(tile_y, luma, 1); fb_memory_cpu_touch(tile_u, chroma, 1); fb_memory_cpu_touch(tile_v, chroma, 1);
    if (!fb::thp_decode(input, available, info, out_y, out_u, out_v)) {
        ++native_failed;
        f_80146328_guest(c);
        return;
    }
    fb_ram_tracking_mark_written(tile_y & 0x3fffffffu, luma);
    fb_ram_tracking_mark_written(tile_u & 0x3fffffffu, chroma);
    fb_ram_tracking_mark_written(tile_v & 0x3fffffffu, chroma);
    ++native_ok;
    c->r[3] = 0;
}

// frames, native decoded, native fell back to guest, compared, mismatched, worst byte delta.
extern "C" void fb_thp_stats(unsigned long long* out) {
    out[0] = frames; out[1] = native_ok; out[2] = native_failed; out[3] = compared; out[4] = mismatched; out[5] = worst;
}
