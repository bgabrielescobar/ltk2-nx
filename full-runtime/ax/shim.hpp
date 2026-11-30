// SPDX-License-Identifier: GPL-2.0-or-later
// Narrow host boundary for the vendored Dolphin AX mixer; no emulated CPU/system facade beyond AX.
#pragma once
#include "ax.hpp"
#include "free_coefficients.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <vector>
using u8=uint8_t; using u16=uint16_t; using u32=uint32_t; using u64=uint64_t;
using s8=int8_t; using s16=int16_t; using s32=int32_t; using s64=int64_t;
namespace gcrt { uint64_t schedule_in(uint64_t ns, std::function<void()> fn); }
[[noreturn]] inline void ax_fail(const char* reason) {
    std::fprintf(stderr,"AX UNSUPPORTED/INVALID: %s\n",reason); std::fflush(stderr);
#ifdef __SWITCH__
    extern void fb_ax_switch_failure();
    fb_ax_switch_failure();
#endif
    std::abort();
}
#define ASSERT(x) do { if (!(x)) ax_fail(#x); } while(0)
#define ERROR_LOG_FMT(cat, format, ...) ax_fail(format)
#define WARN_LOG_FMT(cat, format, ...) ax_fail(format)
#define INFO_LOG_FMT(cat, format, ...) ((void)0)
#define DEBUG_LOG_FMT(cat, format, ...) ((void)0)
namespace Common {
inline u16 swap16(u16 x) { return __builtin_bswap16(x); }
inline u32 swap32(u32 x) { return __builtin_bswap32(x); }
template<class To,class From> To* BitCastPtr(From* p) { return reinterpret_cast<To*>(p); }
}
namespace MathUtil {
template<class T,class U> T SaturatingCast(U value) {
    return static_cast<T>(std::clamp<U>(value,std::numeric_limits<T>::min(),std::numeric_limits<T>::max()));
}
}
template<unsigned Offset,unsigned Bits,class T> struct BitField {
    u16 raw;
    operator T() const { return static_cast<T>((raw>>Offset)&((1u<<Bits)-1)); }
};
enum class GameQuirk { UsesUnimplementedAXCommand, UsesAXInitialTimeDelay, UsesAXWiimoteBiquad, UsesAXWiimoteLowPass };
struct DolphinAnalytics {
    static DolphinAnalytics& Instance() { static DolphinAnalytics a; return a; }
    void ReportGameQuirk(GameQuirk) { ax_fail("AX voice/command feature not implemented by upstream"); }
};
namespace Memory {
class MemoryManager {
    gcrt::DspApi& api;
public:
    explicit MemoryManager(gcrt::DspApi& a):api(a){}
    u8* GetPointerForRange(u32 a,size_t n) {
        if(n>24*1024*1024u) ax_fail("oversize MRAM range");
        auto* p=api.main_memory(a,static_cast<u32>(n));
        if(!p) ax_fail("MRAM range outside MEM1");
        return p;
    }
    template<class T> void CopyFromEmuSwapped(T* dst,u32 a,size_t n) {
        if(n%sizeof(T)) ax_fail("unaligned swapped copy");
        auto* src=GetPointerForRange(a,n);
        for(size_t i=0;i<n/sizeof(T);++i) {
            using U=std::make_unsigned_t<T>; U v=0;
            for(size_t j=0;j<sizeof(T);++j) v=static_cast<U>((v<<8)|src[i*sizeof(T)+j]);
            dst[i]=static_cast<T>(v);
        }
    }
    template<class T> void CopyToEmuSwapped(u32 a,const T* src,size_t n) {
        if(n%sizeof(T)) ax_fail("unaligned swapped copy");
        auto* dst=GetPointerForRange(a,n);
        for(size_t i=0;i<n/sizeof(T);++i) for(size_t j=0;j<sizeof(T);++j)
            dst[i*sizeof(T)+j]=static_cast<u8>(static_cast<std::make_unsigned_t<T>>(src[i])>>(8*(sizeof(T)-1-j)));
    }
    void CopyToEmu(u32 a,const void* src,size_t n) { std::memcpy(GetPointerForRange(a,n),src,n); }
};
}
namespace DSP {
class DSPManager {
    gcrt::DspApi& api;
public:
    explicit DSPManager(gcrt::DspApi& a):api(a){}
    u8 ReadARAM(u32 a) { if(a>=16*1024*1024u) ax_fail("ARAM read out of bounds"); return api.aram_memory()[a]; }
    void WriteARAM(u8 v,u32 a) { if(a>=16*1024*1024u) ax_fail("ARAM write out of bounds"); api.aram_memory()[a]=v; }
};
}
struct AXSystem {
    Memory::MemoryManager memory; DSP::DSPManager dsp;
    explicit AXSystem(gcrt::DspApi& a):memory(a),dsp(a){}
    auto& GetMemory(){return memory;} auto& GetDSP(){return dsp;}
};
namespace DSP::HLE {
struct MailHandler {
    gcrt::DspApi& api;
    void PushMail(u32 m,bool irq,u32 cycles=0) {
        if(cycles) { auto* a=&api; gcrt::schedule_in((uint64_t(cycles)*1000000000ull+81000000-1)/81000000,[a,m,irq]{a->send_mail(m,irq);}); }
        else api.send_mail(m,irq);
    }
};
class DSPHLE {
    AXSystem system;
public:
    MailHandler mail;
    explicit DSPHLE(gcrt::DspApi& a):system(a),mail{a}{}
    auto& GetSystem(){return system;}
    void SetUCode(u32) { ax_fail("AX task reset/swap not integrated"); }
};
class UCodeInterface {
protected:
    MailHandler& m_mail_handler; DSPHLE* m_dsphle; u32 m_crc;
    bool m_upload_setup_in_progress=false;
    static constexpr u32 TASK_MAIL_MASK=0xffff0000,TASK_MAIL_TO_DSP=0xCDD10000;
    static constexpr u32 DSP_INIT=0xDCD10000,DSP_RESUME=0xDCD10001,DSP_YIELD=0xDCD10002;
    static constexpr u32 MAIL_RESUME=0xCDD10000,MAIL_NEW_UCODE=0xCDD10001,MAIL_RESET=0xCDD10002,MAIL_CONTINUE=0xCDD10003;
    explicit UCodeInterface(DSPHLE* d,u32 c):m_mail_handler(d->mail),m_dsphle(d),m_crc(c){}
    void PrepareBootUCode(u32) { ax_fail("AX task upload not integrated"); }
    bool NeedsResumeMail(){return false;}
public:
    virtual ~UCodeInterface()=default;
    virtual void Initialize()=0; virtual void HandleMail(u32)=0; virtual void Update()=0;
};
constexpr u32 UCODE_ROM=0;
}
