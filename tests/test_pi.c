#include "pi.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    fb_pi pi;uint32_t value;uint16_t half;
    fb_pi_init(&pi,0);
    fb_pi_set_source(&pi,0x80,true);
    assert(!fb_pi_external(&pi) && !fb_pi_deliverable(&pi,0x8000));
    assert(fb_pi_write32(&pi,0xCC003004,0x80));
    assert(fb_pi_external(&pi) && !fb_pi_deliverable(&pi,0));
    assert(fb_pi_deliverable(&pi,0x8000));
    fb_pi_set_source(&pi,0x100,true);
    assert(fb_pi_write32(&pi,0xCC003000,0x80));
    assert(!fb_pi_external(&pi) && pi.cause==0x100); /* W1C only selected cause */
    assert(fb_pi_write32(&pi,0x0C003004,0x100));
    assert(fb_pi_external(&pi)); /* Pending cause survives mask change. */
    fb_pi_set_source(&pi,0x100,false);
    assert(!fb_pi_external(&pi));
    assert(fb_pi_write32(&pi,0xCC003004,0x12345678));
    assert(fb_pi_read32(&pi,0x0C003004,&value) && value==0x12345678);
    assert(fb_pi_read16(&pi,0xCC003004,&half) && half==0x1234);
    assert(fb_pi_read16(&pi,0xCC003006,&half) && half==0x5678);
    assert(!fb_pi_read16(&pi,0xCC003005,&half));
    uint32_t before=pi.mask;
    assert(!fb_pi_write32(&pi,0xCC003008,0xFFFFFFFF));
    assert(!fb_pi_write32(&pi,0xCC003005,0xFFFFFFFF));
    assert(pi.mask==before);
    assert(!fb_pi_read32(&pi,0xCC004004,&value));
    /* All mask combinations with independent device sources. */
    for (unsigned causes=0;causes<256;++causes) for (unsigned mask=0;mask<256;++mask) {
        fb_pi_init(&pi,causes);assert(fb_pi_write32(&pi,0xCC003004,mask));
        assert(fb_pi_external(&pi)==((causes&mask)!=0));
    }
    puts("PASS: PI mask/cause, W1C, 65536 source-mask combinations, MSR gate, widths, aliases and rejected MMIO");
}
