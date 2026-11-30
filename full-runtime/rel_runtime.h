#pragma once
#include "gcrt/recomp.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct fb_rel_section {uint32_t offset,size,executable;} fb_rel_section;
typedef struct fb_rel_function {uint32_t offset;gc_func function;} fb_rel_function;
typedef struct fb_rel_relocation {uint32_t offset,kind;int32_t section;uint32_t target;} fb_rel_relocation;
typedef struct fb_rel_module {
    uint32_t id,canonical_text,text_section,section_count,code_bytes;
    const fb_rel_section* sections;
    const fb_rel_function* functions;uint32_t function_count;
    const uint8_t* expected;const uint8_t* mask;
    const fb_rel_relocation* relocations;uint32_t relocation_count;
} fb_rel_module;
extern uint32_t fb_rel_bias[1024],fb_rel_actual_code[1024],fb_rel_code_size[1024];
gc_func fb_rel_lookup(uint32_t target);
static inline uint32_t fb_rel_canonical(uint32_t id,uint32_t actual){
    uint32_t base=fb_rel_actual_code[id];
    return actual>=base&&actual-base<fb_rel_code_size[id]?actual-fb_rel_bias[id]:actual;
}
#define FB_REL_PC(id,pc) ((uint32_t)((pc)+fb_rel_bias[(id)]))
#define FB_REL_CANON(id,pc) fb_rel_canonical((id),(pc))
static inline uint32_t fb_rel_immediate(uint32_t id,uint32_t pc,uint32_t kind){
    uint32_t value=gc_ld16(gc_mem,FB_REL_PC(id,pc)+2);
    return kind==1?value<<16:kind==2?value:(uint32_t)(int32_t)(int16_t)value;
}
#define FB_REL_IMM16(id,pc,kind) fb_rel_immediate((id),(pc),(kind))
#ifdef __cplusplus
}
#endif
