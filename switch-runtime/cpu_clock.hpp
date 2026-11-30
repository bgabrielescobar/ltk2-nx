// CPU clock request for statically translated guests, which run on one host core.
// The same class drives the optional GPU request (0.8.11, Extra > Video > Reloj GPU) when
// constructed with the GPU module ids; it is restored and verified on close the same way.
// Only a rate the system itself lists for the CPU bus is requested (1785 MHz is the
// official boost rate); the GPU and memory clocks are left to the system profile.
// The system resets clocks on dock/undock and profile changes, so callers reapply
// periodically. Refuse writes without a known initial rate; report whether its
// restoration on exit was actually verified.
#pragma once
#include <switch.h>

namespace fb {
class CpuClock {
public:
    explicit CpuClock(int clkrst_module = PcvModuleId_CpuBus, int pcv_module = PcvModule_CpuBus)
        : clkrst_module_(clkrst_module), pcv_module_(pcv_module) {}
    enum class State { off, unavailable, initial_rate_unavailable, rate_not_offered, applied, failed };
    struct Restoration {bool attempted=false,verified=true;u32 expected=0,observed=0;};
    State open(u32 requested_hz) {
        if(opened_)return state_;
        attempted_=false;original_=0;reapplied_=0;restoration_={};
        requested_ = requested_hz;
        use_clkrst_ = hosversionAtLeast(8, 0, 0);
        if (use_clkrst_) {
            if (R_FAILED(clkrstInitialize())) return state_ = State::unavailable;
            if (R_FAILED(clkrstOpenSession(&session_, static_cast<decltype(PcvModuleId_CpuBus)>(clkrst_module_), 3))) { clkrstExit(); return state_ = State::unavailable; }
        } else if (R_FAILED(pcvInitialize())) return state_ = State::unavailable;
        opened_ = true;
        original_ = current();
        if(!original_){release();return state_=State::initial_rate_unavailable;}
        if (!offered(requested_hz)) return state_ = State::rate_not_offered;
        return state_ = apply() ? State::applied : State::failed;
    }
    // Reapplies the request when the system replaced it; true when it is in effect.
    bool maintain() {
        if (state_ != State::applied && state_ != State::failed) return false;
        if (current() == requested_) return true;
        ++reapplied_;
        const bool ok = apply();
        state_ = ok ? State::applied : State::failed;
        return ok;
    }
    Restoration close() {
        if (!opened_) return restoration_;
        if(attempted_){
            restoration_.attempted=true;restoration_.expected=original_;
            const bool set_ok=set(original_);
            restoration_.observed=current();
            restoration_.verified=set_ok&&restoration_.observed==original_;
        }
        release();
        state_=State::off;
        return restoration_;
    }
    u32 current() {
        u32 hz = 0;
        if (!opened_) return 0;
        if (use_clkrst_ ? R_FAILED(clkrstGetClockRate(&session_, &hz)) : R_FAILED(pcvGetClockRate(static_cast<decltype(PcvModule_CpuBus)>(pcv_module_), &hz))) return 0;
        return hz;
    }
    u32 original() const { return original_; }
    unsigned reapplied() const { return reapplied_; }
    State state() const { return state_; }
    static const char* name(State s) {
        switch (s) {
        case State::off: return "off";
        case State::unavailable: return "service-unavailable";
        case State::initial_rate_unavailable: return "initial-rate-unavailable";
        case State::rate_not_offered: return "rate-not-offered";
        case State::applied: return "applied";
        default: return "failed";
        }
    }

private:
    bool offered(u32 hz) {
        u32 rates[32]{};
        s32 count = 0;
        PcvClockRatesListType type{};
        const Result rc = use_clkrst_ ? clkrstGetPossibleClockRates(&session_, rates, 32, &type, &count)
                                      : pcvGetPossibleClockRates(static_cast<decltype(PcvModule_CpuBus)>(pcv_module_), rates, 32, &type, &count);
        if (R_FAILED(rc)) return false;
        if (type == PcvClockRatesListType_Range) return count >= 2 && hz >= rates[0] && hz <= rates[1];
        for (s32 i = 0; i < count && i < 32; ++i) if (rates[i] == hz) return true;
        return false;
    }
    bool set(u32 hz) { return R_SUCCEEDED(use_clkrst_ ? clkrstSetClockRate(&session_, hz) : pcvSetClockRate(static_cast<decltype(PcvModule_CpuBus)>(pcv_module_), hz)); }
    bool apply() { attempted_=true;return set(requested_) && current() == requested_; }
    void release(){
        if(use_clkrst_){clkrstCloseSession(&session_);clkrstExit();}else pcvExit();
        opened_=false;
    }
    int clkrst_module_, pcv_module_;
    ClkrstSession session_{};
    bool use_clkrst_ = false, opened_ = false, attempted_=false;
    Restoration restoration_{};
    u32 requested_ = 0, original_ = 0;
    unsigned reapplied_ = 0;
    State state_ = State::off;
};
} // namespace fb
