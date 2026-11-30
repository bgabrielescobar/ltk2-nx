#include "exception_template.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
static void word(uint8_t *p,uint32_t n) { p[0]=n>>24;p[1]=n>>16;p[2]=n>>8;p[3]=n; }
int main(void) {
    uint8_t dol[0x300]={0};
    word(dol,0x100);word(dol+0x48,0x80030A00);word(dol+0x90,0x200);word(dol+0xE0,0x80030A00);
    word(dol+0x1D0,0x38600000);word(dol+0x1C0,0x60000000);
    fb_mem1 mem={calloc(1,FB_MEM1_SIZE),FB_MEM1_SIZE};assert(mem.bytes);
    assert(fb_dol_load(&mem,dol,sizeof(dol),NULL)==FB_DOL_OK);
    fb_code_guard guard={0};fb_exception_template state={0};
    assert(fb_code_guard_init(&guard,dol,sizeof(dol)));
    assert(fb_code_mark_template(&guard,0x80030A68,0x98));
    assert(!fb_code_instruction(&guard,&mem,0x80030A68)); /* Even unpatched template cannot execute. */
    assert(fb_code_instruction(&guard,&mem,0x80030A00));
    assert(!fb_exception_store(&state,&guard,&mem,0x800308A4,0x80030AD0,0x38600000));
    assert(!fb_exception_store(&state,&guard,&mem,0x800308A0,0xC0030AD0,0x38600000));
    assert(!fb_exception_store(&state,&guard,&mem,0x800308A0,0x80030AD0,0x3860000F));
    assert(!fb_exception_store(&state,&guard,&mem,0x800309EC,0x80030AD0,0x38600000));
    assert(!state.numbers && !state.nops && !state.restored);
    for (unsigned i=0;i<15;++i) {
        assert(fb_exception_store(&state,&guard,&mem,0x800308A0,0x80030AD0,0x38600000|i));
        assert(!fb_exception_store(&state,&guard,&mem,0x800308A0,0x80030AD0,0x38600000|i));
        assert(fb_exception_store(&state,&guard,&mem,0x80030958,0x80030AC0,0x60000000));
        assert(!fb_exception_store(&state,&guard,&mem,0x80030958,0x80030AC0,0x48000063));
        assert(fb_code_invalidate(&guard,&mem,NULL));
    }
    /* Reverting to the original bytes behind the expected overlay must be detected. */
    word(mem.bytes+0x30AD0,0x38600000);
    assert(!fb_code_verify(&guard,&mem,NULL));
    word(mem.bytes+0x30AD0,0x3860000E);
    assert(fb_exception_store(&state,&guard,&mem,0x800309EC,0x80030AD0,0x38600000));
    assert(state.restored && fb_code_verify(&guard,&mem,NULL));
    assert(!fb_code_instruction(&guard,&mem,0x80030AD0));
    assert(!fb_code_write_allowed(&guard,0x80030AD0,4));
    assert(!fb_exception_store(&state,&guard,&mem,0x800308A0,0x80030AD0,0x38600000));
    free(mem.bytes);
    puts("PASS: 15 template variants, exact site/order/value, rejected aliases, restore, AOT exclusion and bypass detection");
}
