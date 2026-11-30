#pragma once
// Minimal SDK service fixture for CpuClock's contract tests. Never used by NROs.
#include <algorithm>
#include <cstdint>
#include <vector>
using u32=std::uint32_t;using s32=std::int32_t;using Result=u32;
#define R_FAILED(r) ((r)!=0)
#define R_SUCCEEDED(r) ((r)==0)
struct ClkrstSession{};
enum PcvClockRatesListType{PcvClockRatesListType_Discrete,PcvClockRatesListType_Range};
enum{PcvModuleId_CpuBus=1,PcvModule_CpuBus=1,PcvModuleId_GPU=2,PcvModule_GPU=2};
namespace clock_mock {
struct Service{
    bool modern=true,fail_init=false,fail_open=false,fail_get=false,fail_set=false,fail_list=false;
    bool fail_get_once_after_set=false,range=false;
    u32 hz=1020000000u;
    unsigned initializes=0,opens=0,closes=0,exits=0;
    std::vector<u32> writes;
    std::vector<u32> rates{1020000000u,1785000000u};
} inline service;
inline Result get(u32* hz){if(service.fail_get)return 1;*hz=service.hz;return 0;}
inline Result set(u32 hz){service.writes.push_back(hz);if(service.fail_set)return 1;service.hz=hz;if(service.fail_get_once_after_set){service.fail_get=true;service.fail_get_once_after_set=false;}return 0;}
inline Result list(u32* rates,s32 capacity,PcvClockRatesListType* type,s32* count){
    if(service.fail_list)return 1;*count=s32(service.rates.size());*type=service.range?PcvClockRatesListType_Range:PcvClockRatesListType_Discrete;
    std::copy_n(service.rates.begin(),std::min(s32(service.rates.size()),capacity),rates);return 0;
}
}
inline bool hosversionAtLeast(int,int,int){return clock_mock::service.modern;}
inline Result clkrstInitialize(){++clock_mock::service.initializes;return clock_mock::service.fail_init?1:0;}
inline Result pcvInitialize(){return clkrstInitialize();}
inline void clkrstExit(){++clock_mock::service.exits;}
inline void pcvExit(){clkrstExit();}
inline Result clkrstOpenSession(ClkrstSession*,int,int){++clock_mock::service.opens;return clock_mock::service.fail_open?1:0;}
inline void clkrstCloseSession(ClkrstSession*){++clock_mock::service.closes;}
inline Result clkrstGetClockRate(ClkrstSession*,u32* hz){return clock_mock::get(hz);}
inline Result pcvGetClockRate(int,u32* hz){return clock_mock::get(hz);}
inline Result clkrstSetClockRate(ClkrstSession*,u32 hz){return clock_mock::set(hz);}
inline Result pcvSetClockRate(int,u32 hz){return clock_mock::set(hz);}
inline Result clkrstGetPossibleClockRates(ClkrstSession*,u32* r,s32 n,PcvClockRatesListType* t,s32* c){return clock_mock::list(r,n,t,c);}
inline Result pcvGetPossibleClockRates(int,u32* r,s32 n,PcvClockRatesListType* t,s32* c){return clock_mock::list(r,n,t,c);}
