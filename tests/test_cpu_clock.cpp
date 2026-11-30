#include "../switch-runtime/cpu_clock.hpp"
#include <cassert>
#include <cstdio>
using clock_mock::service;
using State=fb::CpuClock::State;
static constexpr u32 normal=1020000000u,boost=1785000000u;
static void reset(bool modern){service={};service.modern=modern;}
int main(){
    unsigned cases=0;
    for(bool modern:{false,true}){
        {
            reset(modern);fb::CpuClock clock;assert(clock.open(boost)==State::applied);
            assert(clock.original()==normal&&clock.current()==boost);
            assert(clock.open(boost)==State::applied&&service.initializes==1); // Original is not overwritten.
            service.hz=816000000;assert(clock.maintain()&&clock.reapplied()==1);
            auto restored=clock.close();assert(restored.attempted&&restored.verified&&restored.expected==normal&&restored.observed==normal);
            assert(service.hz==normal&&service.exits==1&&service.writes.size()==3);
            clock.close();assert(service.exits==1&&service.writes.size()==3);++cases;
        }
        for(bool zero:{false,true}){
            reset(modern);service.fail_get=!zero;if(zero)service.hz=0;
            fb::CpuClock clock;assert(clock.open(boost)==State::initial_rate_unavailable);
            assert(service.writes.empty()&&service.exits==1&&!clock.maintain());
            assert(!clock.close().attempted);++cases;
        }
        {
            reset(modern);service.rates={normal};fb::CpuClock clock;
            assert(clock.open(boost)==State::rate_not_offered);assert(service.writes.empty());
            assert(!clock.close().attempted&&service.exits==1);++cases;
        }
        {
            reset(modern);service.fail_list=true;fb::CpuClock clock;
            assert(clock.open(boost)==State::rate_not_offered&&service.writes.empty());
            clock.close();assert(service.exits==1);++cases;
        }
        {
            reset(modern);service.range=true;service.rates={normal,boost};fb::CpuClock clock;
            assert(clock.open(boost)==State::applied);assert(clock.close().verified&&service.hz==normal);++cases;
        }
        {
            reset(modern);service.fail_get_once_after_set=true;fb::CpuClock clock;
            assert(clock.open(boost)==State::failed&&service.hz==boost);
            service.fail_get=false;auto restored=clock.close();assert(restored.verified&&service.hz==normal);++cases;
        }
        {
            reset(modern);fb::CpuClock clock;assert(clock.open(boost)==State::applied);
            service.fail_set=true;auto restored=clock.close();assert(restored.attempted&&!restored.verified&&restored.observed==boost);
            assert(service.exits==1);++cases;
        }
        {
            reset(modern);fb::CpuClock clock;assert(clock.open(boost)==State::applied);
            service.fail_get=true;auto restored=clock.close();assert(restored.attempted&&!restored.verified&&restored.observed==0);
            assert(service.hz==normal&&service.exits==1);++cases;
        }
        {
            reset(modern);service.fail_init=true;fb::CpuClock clock;
            assert(clock.open(boost)==State::unavailable&&service.writes.empty());
            assert(!clock.close().attempted&&service.exits==0);++cases;
        }
        if(modern){reset(true);service.fail_open=true;fb::CpuClock clock;
            assert(clock.open(boost)==State::unavailable);clock.close();assert(service.writes.empty()&&service.exits==1&&service.closes==0);++cases;
        }
    }
    std::printf("PASS CPU clock SDK contract: %u cases; unknown rates block writes, offered rates only, profile reapply, verified restoration, failure reporting, idempotence; no physical clock claim\n",cases);
}
