#include "gcrt/runtime.hpp"
#include "rel_runtime.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <cstring>
#include "fb_rel_catalog.h"

static void test_catalog(){
    unsigned functions=0;
    for(unsigned which=0;which<fb_rel_module_count;++which){
        const auto& m=fb_rel_modules[which];
        for(uint32_t header:{0x80400000u,0x80510000u}){
            gc_st32(gc_mem,header,m.id);gc_st32(gc_mem,header+12,m.section_count);
            gc_st32(gc_mem,header+16,header+0x48);gc_st32(gc_mem,header+28,2);
            uint32_t bases[32]{};
            for(unsigned s=0;s<m.section_count;++s){
                const auto& section=m.sections[s];
                bases[s]=!section.size?0:section.offset?header+section.offset:0x81000000u;
                gc_st32(gc_mem,header+0x48+s*8,bases[s]|section.executable);
                gc_st32(gc_mem,header+0x4c+s*8,section.size);
            }
            const uint32_t code=bases[m.text_section];
            std::memcpy(gcrt::phys(code&0x01ffffffu),m.expected,m.code_bytes);
            // Apply the documented REL fixups independently of native PC bias.
            for(unsigned n=0;n<m.relocation_count;++n){
                const auto& r=m.relocations[n];uint32_t target=r.section<0?r.target:bases[r.section]+r.target;
                uint32_t site=code+r.offset;
                if(r.kind==10)gc_st32(gc_mem,site,(gc_ld32(gc_mem,site)&0xfc000003u)|((target-site)&0x03fffffcu));
                else gc_st16(gc_mem,site,r.kind==6?(target+0x8000u)>>16:r.kind==5?target>>16:target);
            }
            for(unsigned f=0;f<m.function_count;++f){
                assert(fb_rel_lookup(code+m.functions[f].offset)==m.functions[f].function);
                assert(FB_REL_PC(m.id,m.canonical_text+m.functions[f].offset)==code+m.functions[f].offset);
                ++functions;
            }
            assert(gc_ld32(gc_mem,code)==0x4e800020u); // actual original prolog
            gc_ctx ctx{};ctx.r[3]=0x12345678;ctx.lr=0x80003140;
            fb_rel_lookup(code)(&ctx);assert(ctx.r[3]==0x12345678&&ctx.lr==0x80003140);
            const auto old=gc_ld8(gc_mem,code);gc_st8(gc_mem,code,old^1);
            assert(!fb_rel_lookup(code));gc_st8(gc_mem,code,old);
        }
    }
    printf("PASS catalog relocation at two bases: %u modules, %u function lookups; native original prologs and modified-code rejection\n",fb_rel_module_count,functions);
}
int main(int argc,char** argv){
    assert(gcrt::memory_init());test_catalog();
    if(argc<2||!std::ifstream(argv[1]).good()){puts("SKIP: original-game RAM evidence unavailable");return 77;}
    std::ifstream file(argv[1],std::ios::binary);
    assert(file.read(reinterpret_cast<char*>(gcrt::phys(0)),gcrt::kRamSize));
    auto entry=fb_rel_lookup(0x8036dd38);assert(entry);
    assert(FB_REL_PC(99,0x80299c80)==0x8036dd38);
    assert(FB_REL_CANON(99,0x8036dd68)==0x80299cb0);
    gc_ctx c{};for(unsigned n=0;n<32;++n)c.r[n]=0x12340000+n;c.lr=0x800a8ca8;
    entry(&c);for(unsigned n=0;n<32;++n)assert(c.r[n]==0x12340000+n);
    const auto old=gc_ld8(gc_mem,0x8036dd38);gc_st8(gc_mem,0x8036dd38,old^1);assert(!fb_rel_lookup(0x8036dd38));gc_st8(gc_mem,0x8036dd38,old);
    const auto branch=gc_ld32(gc_mem,0x8036dd4c);gc_st32(gc_mem,0x8036dd4c,branch^4);assert(!fb_rel_lookup(0x8036dd38));gc_st32(gc_mem,0x8036dd4c,branch);assert(fb_rel_lookup(0x8036dd38));
    assert(!fb_rel_lookup(0x00000060));
    c.r[11]=0x80600080;
    auto save=fb_rel_lookup(0x80059448),restore=fb_rel_lookup(0x80059494);assert(save&&restore);
    save(&c);for(unsigned n=15;n<32;++n){assert(gc_ld32(gc_mem,c.r[11]+uint32_t(4*int(n)-128))==0x12340000+n);c.r[n]=0;}
    restore(&c);for(unsigned n=15;n<32;++n)assert(c.r[n]==0x12340000+n);
    c.r[11]=0x80600100;
    for(unsigned n=0;n<32;++n){uint64_t bits=0x7ff8000000001000ull+n;std::memcpy(&c.f[n],&bits,8);c.ps1[n]=n+0.25;}
    save=fb_rel_lookup(0x800593d4);restore=fb_rel_lookup(0x80059420);assert(save&&restore);
    save(&c);for(unsigned n=24;n<32;++n){assert(gc_ld64(gc_mem,c.r[11]+uint32_t(8*int(n)-256))==0x7ff8000000001000ull+n);c.f[n]=0;}
    restore(&c);for(unsigned n=24;n<32;++n){uint64_t bits;std::memcpy(&bits,&c.f[n],8);assert(bits==0x7ff8000000001000ull+n);assert(c.ps1[n]==n+0.25);}
    const auto helper=gc_ld32(gc_mem,0x800593d4);gc_st32(gc_mem,0x800593d4,helper^4);assert(!fb_rel_lookup(0x800593d4));gc_st32(gc_mem,0x800593d4,helper);
    puts("PASS real loaded REL99: exact instruction/relocation guard, native prolog, relocated PC, SDK aliases, corrupted code/import rejected");
}
