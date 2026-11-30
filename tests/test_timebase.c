#include "timebase.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    assert(fb_timebase_from_ns(0)==0);
    assert(fb_timebase_from_ns(24)==0);
    assert(fb_timebase_from_ns(25)==1);
    assert(fb_timebase_from_ns(1999)==80);
    assert(fb_timebase_from_ns(2000)==81);
    assert(fb_timebase_from_ns(1000000000)==40500000);
    uint64_t values[]={0,1,1999,2000,0xFFFFFFFFu,UINT64_MAX/2,UINT64_MAX};
    for (unsigned i=0;i<sizeof(values)/sizeof(values[0]);++i)
        assert(fb_timebase_from_ns(values[i])==(uint64_t)(((__uint128_t)values[i]*81)/2000));
    puts("PASS: timebase conversion, 40.5 MHz, rounding and maximum input");
}
