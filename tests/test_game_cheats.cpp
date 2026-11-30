// Unit test for full-runtime/game_cheats.hpp on a fake 24 MiB MEM1 (no game needed).
#include "game_cheats.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace gcrt {
[[noreturn]] void fatal(const char* fmt, ...) { std::fprintf(stderr, "FATAL: %s\n", fmt); std::abort(); }
}

static std::vector<std::uint8_t> ram(0x1800000);
static void put16(std::uint32_t a, std::uint32_t v) { auto* p = gcrt::phys(a); p[0] = std::uint8_t(v >> 8); p[1] = std::uint8_t(v); }
static void put32(std::uint32_t a, std::uint32_t v) { auto* p = gcrt::phys(a); p[0] = std::uint8_t(v >> 24); p[1] = std::uint8_t(v >> 16); p[2] = std::uint8_t(v >> 8); p[3] = std::uint8_t(v); }
static std::uint32_t get16(std::uint32_t a) { const auto* p = gcrt::phys(a); return std::uint32_t(p[0]) << 8 | p[1]; }
static std::uint32_t get32(std::uint32_t a) { const auto* p = gcrt::phys(a); return std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | p[3]; }

int main() {
    gc_mem = ram.data();
    constexpr std::uint32_t mission = 0x00223C80, hp = 0x00223C98, exp = 0x0025D044, gold = 0x0025D020;
    auto& o = fb::extra_options();

    // Off: nothing is written.
    { fb::GameCheats c; put32(mission, 0x44bb8000); put16(hp, 100); c.apply(); put16(hp, 70); c.apply(); assert(get16(hp) == 70); }

    // Health x2: 30 damage keeps 15; x5: 3 damage keeps at least 1; lethal 0 is left alone.
    o.hp_mult = 2;
    { fb::GameCheats c; put16(hp, 100); c.apply(); put16(hp, 70); c.apply(); assert(get16(hp) == 85);
      put16(hp, 80); c.apply(); assert(get16(hp) == 83); // 5 damage -> 2 kept
      put16(hp, 0); c.apply(); assert(get16(hp) == 0);
      put16(hp, 100); c.apply(); put16(hp, 120); c.apply(); assert(get16(hp) == 120); } // healing untouched
    o.hp_mult = 5;
    { fb::GameCheats c; put16(hp, 50); c.apply(); put16(hp, 47); c.apply(); assert(get16(hp) == 49); }
    // Infinite: the previous value comes back, even from 0.
    o.hp_mult = 0;
    { fb::GameCheats c; put16(hp, 60); c.apply(); put16(hp, 10); c.apply(); assert(get16(hp) == 60);
      put16(hp, 0); c.apply(); assert(get16(hp) == 60); }
    // Outside a mission (block zero) health is never touched.
    { fb::GameCheats c; put32(mission, 0); put16(hp, 60); c.apply(); put16(hp, 5); c.apply(); assert(get16(hp) == 5); }
    o.hp_mult = 1;

    // EXP x3: a gain of 100 becomes 300; a load from 0 or a huge jump is not multiplied; cap 99999.
    o.exp_mult = 3;
    { fb::GameCheats c; put32(exp, 0); c.apply(); put32(exp, 5000); c.apply(); assert(get32(exp) == 5000); // load from 0
      put32(exp, 5100); c.apply(); assert(get32(exp) == 5300);
      put32(exp, 900000); c.apply(); assert(get32(exp) == 900000);                                   // jump: load
      put32(exp, 99000); c.apply(); put32(exp, 99900); c.apply(); assert(get32(exp) == 99999); }    // cap
    o.exp_mult = 1;
    // Gold x2: gains doubled, spending untouched, cap 999999.
    o.gold_mult = 2;
    { fb::GameCheats c; put32(gold, 1000); c.apply(); put32(gold, 1500); c.apply(); assert(get32(gold) == 2000);
      put32(gold, 800); c.apply(); assert(get32(gold) == 800);
      put32(gold, 999000); c.apply(); put32(gold, 999800); c.apply(); assert(get32(gold) == 999999); }
    o.gold_mult = 1;

    std::puts("PASS game-cheats: health xN/infinite, EXP and gold multipliers, loads and caps");
    return 0;
}
