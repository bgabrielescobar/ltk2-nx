#include "gcrt/runtime.hpp"
#include "extra_options.hpp"
#include <cassert>
#include <cstdio>
extern "C" void f_800BA474(gc_ctx*);
extern "C" void f_800BA658(gc_ctx*);
static gc_ctx context(unsigned side){gc_ctx c{};c.r[1]=0x80295000;c.r[2]=0x8028D140;c.r[13]=0x8028C5E0;c.r[3]=side;return c;}
int main(){
    assert(gcrt::memory_init());
    for(unsigned multiplier:{1u,2u,3u,5u})for(unsigned side:{0u,1u}){
        fb::extra_options().experience=multiplier;
        const uint32_t marshal=side?0x801BEE18:0x801BDBCC;
        const uint32_t battle=0x801BF7E0+side*0x114,monster=0x80400000+side*0x100;
        gc_st8(gc_mem,battle+0x110,0);gc_st32(gc_mem,battle,monster);
        gc_st16(gc_mem,marshal+12,100);
        auto c=context(side);c.r[4]=10;f_800BA658(&c);
        assert(gc_ld16(gc_mem,marshal+12)==100+10*(side?1:multiplier));
        gc_st16(gc_mem,monster+0x16,100);
        c=context(side);c.r[4]=0;c.r[5]=10;f_800BA474(&c);
        assert(gc_ld16(gc_mem,monster+0x16)==100+16*(side?1:multiplier));
    }
    puts("PASS original recompiled reward functions: x1/x2/x3/x5, monster stat bonus, enemies unchanged");
}
