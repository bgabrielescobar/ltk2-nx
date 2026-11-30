#include "frontend_clock.hpp"
#include <atomic>
static std::atomic<std::uint64_t> offset_ns{0}, frozen_ns{~0ull};
static std::uint64_t pause_start;
std::uint64_t fb_guest_clock_ns(std::uint64_t real){
    auto frozen=frozen_ns.load(std::memory_order_acquire);
    return frozen!=~0ull?frozen:real-offset_ns.load(std::memory_order_relaxed);
}
void fb_pause_guest_clock(std::uint64_t real){
    if(frozen_ns.load()!=~0ull)return;
    pause_start=real;frozen_ns.store(real-offset_ns.load(),std::memory_order_release);
}
void fb_resume_guest_clock(std::uint64_t real){
    if(frozen_ns.load()==~0ull)return;
    offset_ns.fetch_add(real-pause_start,std::memory_order_relaxed);
    frozen_ns.store(~0ull,std::memory_order_release);
}
