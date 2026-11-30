#include "code_guard.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
static void word(uint8_t *p,uint32_t n) { p[0]=n>>24;p[1]=n>>16;p[2]=n>>8;p[3]=n; }
int main(void) {
    uint8_t dol[0x120]={0};
    word(dol,0x100);word(dol+0x48,0x80003100);word(dol+0x90,0x20);word(dol+0xE0,0x80003100);
    memset(dol+0x100,0x42,0x20);
    fb_mem1 mem={calloc(1,FB_MEM1_SIZE),FB_MEM1_SIZE};assert(mem.bytes);
    assert(fb_dol_load(&mem,dol,sizeof(dol),NULL)==FB_DOL_OK);
    fb_code_guard guard={0};assert(fb_code_guard_init(&guard,dol,sizeof(dol)));
    assert(fb_code_instruction(&guard,&mem,0x80003100));
    assert(fb_code_instruction(&guard,&mem,0xC0003100));
    assert(!fb_code_instruction(&guard,&mem,0x80003102));
    for (unsigned i=0;i<3;++i) {
        uint32_t base=i==0?0:i==1?0x80000000u:0xC0000000u;
        assert(!fb_code_write_allowed(&guard,base+0x3100,4));
        assert(!fb_code_write_allowed(&guard,base+0x30FF,2));
        assert(!fb_code_write_allowed(&guard,base+0x311F,2));
        assert(fb_code_write_allowed(&guard,base+0x3120,4));
    }
    assert(!fb_code_write_allowed(&guard,0xCC008000,4));
    assert(!fb_code_write_allowed(&guard,0x80003100,(size_t)-1));
    uint32_t changed=0;
    assert(fb_code_invalidate(&guard,&mem,&changed) && guard.invalidations==1);
    mem.bytes[0x3101]^=1; /* Simulate a bypass of the checked store path. */
    assert(!fb_code_instruction(&guard,&mem,0x80003100));
    assert(!fb_code_invalidate(&guard,&mem,&changed));
    assert(changed==0x80003101 && guard.invalidations==1);
    assert(!fb_code_guard_init(&guard,dol,sizeof(dol)-1));
    assert(guard.count==1); /* Rejected initialization does not corrupt existing guard. */
    free(mem.bytes);
    puts("PASS: code-write aliases, cross-boundary stores, changed opcode, invalidation generation, bounds");
}
