#include "rel_runtime.h"
#include "gcrt/runtime.hpp"
#ifndef FB_BOUNDED_MEMORY
#include "memory_coherence.h"
#endif
#include <array>
#include <cstring>
#if __has_include("fb_rel_catalog.h")
#include "fb_rel_catalog.h"
#else
static constexpr unsigned fb_rel_module_count=0;
static const fb_rel_module* fb_rel_modules=nullptr;
static constexpr uint32_t fb_rel_save_gpr_base=0,fb_rel_restore_gpr_base=0;
static constexpr uint32_t fb_rel_save_fpr_base=0,fb_rel_restore_fpr_base=0;
#endif
extern "C" {
uint32_t fb_rel_bias[1024]{},fb_rel_actual_code[1024]{},fb_rel_code_size[1024]{};
}
namespace {
struct Loaded {uint32_t header=0;const fb_rel_module* module=nullptr;};
std::array<Loaded,1024> loaded;
uint32_t word(uint32_t address){return gc_ld32(gc_mem,address);}
bool valid(const Loaded& at){
    const auto& m=*at.module;
    if(word(at.header)!=m.id||word(at.header+12)!=m.section_count||word(at.header+16)!=at.header+0x48||word(at.header+28)!=2)return false;
    std::array<uint32_t,32> bases{};
    for(unsigned s=0;s<m.section_count;++s){
        const auto base=word(at.header+0x48+s*8)&~1u,size=word(at.header+0x4c+s*8);
        if(size!=m.sections[s].size)return false;
        if(size&&!gcrt::phys_ok(base,size))return false;
        if(size&&m.sections[s].offset&&base!=at.header+m.sections[s].offset)return false;
        bases[s]=base;
    }
    const uint32_t code=bases[m.text_section];
    fb_memory_cpu_touch(code,m.code_bytes,0);
    const auto* image=gcrt::phys(code&0x01ffffffu);
    for(uint32_t n=0;n<m.code_bytes;++n)
        if((image[n]&m.mask[n])!=(m.expected[n]&m.mask[n]))return false;
    for(unsigned n=0;n<m.relocation_count;++n){
        const auto& r=m.relocations[n];
        const uint32_t target=r.section<0?r.target:bases[unsigned(r.section)]+r.target;
        const uint32_t site=code+r.offset;
        if(r.kind==10){if((word(site)&0x03fffffcu)!=((target-site)&0x03fffffcu))return false;}
        else{
            uint32_t expected=r.kind==6?(target+0x8000u)>>16:r.kind==5?target>>16:target;
            if(gc_ld16(gc_mem,site)!=(expected&65535))return false;
        }
    }
    return true;
}
gc_func function(const Loaded& entry,uint32_t target){
    const auto& m=*entry.module;
    const auto code=word(entry.header+0x48+m.text_section*8)&~1u;
    if(target<code||target-code>=m.code_bytes||!valid(entry))return nullptr;
    for(unsigned n=0;n<m.function_count;++n)if(m.functions[n].offset==target-code){
        fb_rel_actual_code[m.id]=code;fb_rel_code_size[m.id]=m.code_bytes;fb_rel_bias[m.id]=code-m.canonical_text;
        return m.functions[n].function;
    }
    return nullptr;
}
template<unsigned First,bool Save,bool Float>void register_alias(gc_ctx* c){
    for(unsigned n=First;n<32;++n){
        const auto address=c->r[11]+uint32_t((Float?8:4)*(int(n)-32));
        if constexpr(Float){
            uint64_t bits;
            if constexpr(Save){std::memcpy(&bits,&c->f[n],8);gc_st64(gc_mem,address,bits);}
            else{bits=gc_ld64(gc_mem,address);std::memcpy(&c->f[n],&bits,8);}
        }else{
            if constexpr(Save)gc_st32(gc_mem,address,c->r[n]);else c->r[n]=gc_ld32(gc_mem,address);
        }
    }
}
template<bool Save,bool Float>gc_func sdk_registers(uint32_t target,uint32_t base){
    if(!base||target<base||(target-base)%4||(target-base)/4>=18)return nullptr;
    const unsigned first=14+(target-base)/4;
    for(unsigned n=first;n<32;++n){
        const uint32_t opcode=Float?(Save?54u:50u):(Save?36u:32u);
        const uint32_t expected=(opcode<<26)|(n<<21)|(11u<<16)|(uint32_t((Float?8:4)*(int(n)-32))&65535);
        if(word(target+(n-first)*4)!=expected)return nullptr;
    }
    if(word(target+(32-first)*4)!=0x4e800020)return nullptr;
    static constexpr gc_func functions[]={register_alias<14,Save,Float>,register_alias<15,Save,Float>,register_alias<16,Save,Float>,register_alias<17,Save,Float>,register_alias<18,Save,Float>,register_alias<19,Save,Float>,register_alias<20,Save,Float>,register_alias<21,Save,Float>,register_alias<22,Save,Float>,register_alias<23,Save,Float>,register_alias<24,Save,Float>,register_alias<25,Save,Float>,register_alias<26,Save,Float>,register_alias<27,Save,Float>,register_alias<28,Save,Float>,register_alias<29,Save,Float>,register_alias<30,Save,Float>,register_alias<31,Save,Float>};
    return functions[first-14];
}
}
extern "C" gc_func fb_rel_lookup(uint32_t target){
    if(auto f=sdk_registers<true,false>(target,fb_rel_save_gpr_base))return f;
    if(auto f=sdk_registers<false,false>(target,fb_rel_restore_gpr_base))return f;
    if(auto f=sdk_registers<true,true>(target,fb_rel_save_fpr_base))return f;
    if(auto f=sdk_registers<false,true>(target,fb_rel_restore_fpr_base))return f;
    if(target<0x80000000u||target>=0x81800000u||(target&3))return nullptr;
    for(const auto& entry:loaded)if(entry.module)if(auto f=function(entry,target))return f;
    const uint32_t first=target&~31u,limit=target>0x80008000u?target-0x8000:0x80000000u;
    for(uint32_t header=first;header>=limit&&gcrt::phys_ok(header,0x148);header-=32){
        const auto id=word(header);if(!id||id>=loaded.size())continue;
        for(unsigned n=0;n<fb_rel_module_count;++n){
            const auto& m=fb_rel_modules[n];if(m.id!=id||m.section_count>32)continue;
            Loaded candidate{header,&m};if(auto f=function(candidate,target)){
                const bool changed=loaded[id].header!=header;
                loaded[id]=candidate;
                if(changed)gcrt::log("REL_NATIVE id=%u header=%08x code=%08x functions=%u\n",id,header,fb_rel_actual_code[id],m.function_count);
                return f;
            }
        }
        if(header<0x80000020u)break;
    }
    return nullptr;
}
