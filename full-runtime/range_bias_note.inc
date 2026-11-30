// Inserted into the private copy of src/gx/direct.cpp by prepare_gx.py (see the comment there).
#include <atomic>
namespace {
std::atomic<unsigned long long> range_bias_draws{0};
std::atomic<unsigned> range_bias_last[6]{};
}
extern "C" void fb_gx_range_bias_note(unsigned wrap_s, unsigned wrap_t, unsigned s, unsigned t, unsigned width, unsigned height) {
    range_bias_draws.fetch_add(1, std::memory_order_relaxed);
    const unsigned v[6] = {wrap_s, wrap_t, s, t, width, height};
    for (unsigned i = 0; i < 6; ++i) range_bias_last[i].store(v[i], std::memory_order_relaxed);
}
// Total draws so far; last6 receives wrap_s, wrap_t, scale s, scale t, width, height of the latest.
extern "C" unsigned long long fb_gx_range_bias_count(unsigned* last6) {
    if (last6) for (unsigned i = 0; i < 6; ++i) last6[i] = range_bias_last[i].load(std::memory_order_relaxed);
    return range_bias_draws.load(std::memory_order_relaxed);
}
std::atomic<unsigned long long> cylindrical_draws{0};
extern "C" void fb_gx_cylindrical_note() { cylindrical_draws.fetch_add(1, std::memory_order_relaxed); }
extern "C" unsigned long long fb_gx_cylindrical_count() { return cylindrical_draws.load(std::memory_order_relaxed); }
