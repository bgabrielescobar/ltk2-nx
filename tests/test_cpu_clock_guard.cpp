#include "../switch-runtime/cpu_clock.hpp"
#include <cassert>
#include <cstdio>
int main(){
    for(bool modern:{false,true}){
        clock_mock::service={};clock_mock::service.modern=modern;clock_mock::service.fail_get=true;
        fb::CpuClock clock;clock.open(1785000000u);
        assert(clock_mock::service.writes.empty());
        clock.close();
        assert(clock_mock::service.writes.empty());
        assert(clock_mock::service.exits==1);
    }
    puts("PASS CPU clock unknown initial rate: no clock writes, service released, legacy and modern SDK paths");
}
