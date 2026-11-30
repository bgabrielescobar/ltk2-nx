// Lost Kingdoms II (GR2E52 rev0) cheats for the Extra menu's "Trucos" screen.
//
// Addresses come from the public US Action Replay codes, decrypted with Dolphin's ARDecrypt
// (research/dolphin-ax): "Unlimited Health" 02223C98 00002706, "Max Health" 0225D2D2 0000270F,
// "Max & Unlimited Gold" 0425D020 000F423F, "Fast Level Ups" 0425D044 0001869F. A host capture
// confirmed the in-mission block at 0x80223C80 (zero outside missions, current HP = 100 at
// 0x80223C98, magic at 0x80223C9A dropping as cards are summoned).
//
// Runs on the guest thread once per VI retrace. Nothing is written while every multiplier is 1.
//  - Health xN: when current HP drops, only damage / N is kept (at least 1). Infinite restores
//    the previous value. A drop to 0 is left alone for xN, so a hit the game already treated as
//    lethal is not undone halfway through its defeat sequence.
//  - EXP / Gold xN: a gain of d becomes d * N, capped at the codes' maxima (99999 / 999999).
//    Changes from 0 (title, loading a card) or larger than kMaxGain are taken as loads, not gains.
#pragma once
#include "extra_options.hpp"
#include "gcrt/runtime.hpp"
#include <algorithm>
#include <cstdint>

namespace fb {

struct GameCheatStats { std::uint64_t hp_restored = 0, exp_added = 0, gold_added = 0; };

class GameCheats {
public:
    void apply() {
        const auto& o = extra_options();
        apply_hp(o.hp_mult);
        apply_gain(kExp, exp_, exp_valid_, o.exp_mult, 99999u, stats_.exp_added);
        apply_gain(kGold, gold_, gold_valid_, o.gold_mult, 999999u, stats_.gold_added);
    }
    const GameCheatStats& stats() const { return stats_; }

private:
    static constexpr std::uint32_t kMission = 0x00223C80u, kHp = 0x00223C98u, kExp = 0x0025D044u, kGold = 0x0025D020u;
    static constexpr std::uint32_t kMaxGain = 200000u;
    static std::uint32_t read16(std::uint32_t a) { const auto* p = gcrt::phys(a); return std::uint32_t(p[0]) << 8 | p[1]; }
    static std::uint32_t read32(std::uint32_t a) { const auto* p = gcrt::phys(a); return std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | p[3]; }
    static void write16(std::uint32_t a, std::uint32_t v) { gcrt::ram_will_write(a, 2); auto* p = gcrt::phys(a); p[0] = std::uint8_t(v >> 8); p[1] = std::uint8_t(v); }
    static void write32(std::uint32_t a, std::uint32_t v) {
        gcrt::ram_will_write(a, 4); auto* p = gcrt::phys(a);
        p[0] = std::uint8_t(v >> 24); p[1] = std::uint8_t(v >> 16); p[2] = std::uint8_t(v >> 8); p[3] = std::uint8_t(v);
    }
    void apply_hp(unsigned mult) {
        if (mult == 1 || read32(kMission) == 0) { hp_valid_ = false; return; }   // off, or not in a mission
        const std::uint32_t cur = read16(kHp);
        if (!hp_valid_ || cur >= hp_) { hp_ = cur; hp_valid_ = cur != 0; return; }
        if (mult == 0) { write16(kHp, hp_); ++stats_.hp_restored; return; }
        if (cur == 0) { hp_ = 0; hp_valid_ = false; return; }
        const std::uint32_t damage = hp_ - cur, kept = std::max<std::uint32_t>(1, damage / mult);
        const std::uint32_t value = hp_ - kept;
        if (value != cur) { write16(kHp, value); ++stats_.hp_restored; }
        hp_ = value;
    }
    static void apply_gain(std::uint32_t at, std::uint32_t& last, bool& valid, unsigned mult, std::uint32_t cap, std::uint64_t& added) {
        const std::uint32_t cur = read32(at);
        if (mult <= 1 || !valid || cur == 0 || cur <= last || cur - last > kMaxGain || last >= cap) { last = cur; valid = cur != 0; return; }
        const std::uint64_t gain = std::uint64_t(cur - last) * (mult - 1);
        const std::uint32_t value = std::uint32_t(std::min<std::uint64_t>(cap, std::max<std::uint64_t>(cur, cur + gain)));
        if (value != cur) { write32(at, value); added += value - cur; }
        last = value;
    }
    std::uint32_t hp_ = 0, exp_ = 0, gold_ = 0;
    bool hp_valid_ = false, exp_valid_ = false, gold_valid_ = false;
    GameCheatStats stats_;
};

} // namespace fb
