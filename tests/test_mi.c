#include "mi.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    fb_mi mi;uint32_t word;uint16_t half;
    fb_mi_init(&mi);
    assert(fb_mi_read32(&mi,0xCC00401C,&word) && word==0);
    assert(fb_mi_write32(&mi,0xCC00401C,0xA5B6C7D8));
    assert(fb_mi_read16(&mi,0x0C00401C,&half) && half==0xA5B6);
    assert(fb_mi_read16(&mi,0x0C00401E,&half) && half==0xC7D8);
    assert(fb_mi_write16(&mi,0xCC00401E,0xFFFF));
    assert(fb_mi_read16(&mi,0xCC00401E,&half) && half==0xFFFF); /* direct write, not PI W1C */
    assert(!fb_mi_write32(&mi,0xCC00401E,0));
    assert(mi.irq_mask==0xA5B6 && mi.irq_flag==0xFFFF);
    assert(!fb_mi_read16(&mi,0xCC00401D,&half));
    assert(!fb_mi_write16(&mi,0xCC004010,1)); /* protection control unimplemented */
    assert(!fb_mi_write16(&mi,0xCC004020,1));
    assert(fb_mi_read32(&mi,0x0C00401C,&word) && word==0xA5B6FFFF);
    puts("PASS: MI mask/flag direct storage, big-endian pair, aliases, no partial writes, unsupported controls rejected");
}
