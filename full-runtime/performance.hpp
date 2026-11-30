#pragma once
#include <chrono>
#include <cstdint>
#include <cstdlib>

namespace fb {
inline std::uint64_t performance_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct RendererTiming {
    std::uint64_t draw_us = 0, display_copy_us = 0, texture_copy_us = 0, peek_us = 0;
    std::uint64_t primitive_commands = 0, draw_groups = 0, vertices = 0;
};
// CPU-side call wall time, including driver waits; not GPU timestamp queries.
struct AccumulateTime {
    std::uint64_t& target;
    const std::uint64_t start = performance_us();
    explicit AccumulateTime(std::uint64_t& value) : target(value) {}
    ~AccumulateTime() { target += performance_us() - start; }
};
inline bool environment_enabled(const char* name) {
    const char* value = std::getenv(name);
    return value && value[0] == '1' && value[1] == '\0';
}
}
