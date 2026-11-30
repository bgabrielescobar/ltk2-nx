#pragma once
#include <cstdint>
std::uint64_t fb_guest_clock_ns(std::uint64_t real);
void fb_pause_guest_clock(std::uint64_t real);
void fb_resume_guest_clock(std::uint64_t real);
