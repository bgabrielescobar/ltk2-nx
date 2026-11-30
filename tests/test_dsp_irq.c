#include "dsp_irq.h"
#include <assert.h>
#include <stdio.h>
static uint16_t bits(unsigned n) { return (n&1?8:0)|(n&2?0x20:0)|(n&4?0x80:0); }
int main(void) {
    fb_pi pi;fb_dsp_irq dsp;uint16_t v;
    for (unsigned flags=0;flags<8;++flags) for (unsigned masks=0;masks<8;++masks) {
        fb_pi_init(&pi,0x10000);fb_dsp_irq_init(&dsp);
        assert(fb_pi_write32(&pi,0xCC003004,0x40));
        assert(fb_dsp_irq_raise(&dsp,&pi,bits(flags)));
        assert(!fb_pi_external(&pi));
        assert(fb_dsp_irq_write16(&dsp,&pi,0xCC00500A,4|(bits(masks)<<1)));
        assert(fb_pi_external(&pi)==((flags&masks)!=0));
        assert(fb_dsp_irq_read16(&dsp,0x0C00500A,&v) && v==(4|bits(flags)|(bits(masks)<<1)));
        assert(fb_dsp_irq_write16(&dsp,&pi,0xCC00500A,v));
        assert(!dsp.flags && !fb_pi_external(&pi)); /* status write-one-to-clear */
    }
    fb_pi_init(&pi,0x10000);fb_dsp_irq_init(&dsp);
    assert(fb_dsp_irq_raise(&dsp,&pi,0xA8));
    assert(fb_dsp_irq_write16(&dsp,&pi,0xCC00500A,4|0x150|8));
    assert(dsp.flags==0xA0 && (pi.cause&0x40)); /* only selected flag acknowledged */
    assert(fb_pi_write32(&pi,0xCC003004,0x40));
    assert(!fb_pi_deliverable(&pi,0) && fb_pi_deliverable(&pi,0x8000));
    uint16_t flags=dsp.flags,masks=dsp.masks;
    assert(!fb_dsp_irq_write16(&dsp,&pi,0xCC00500A,0)); /* unhalt */
    assert(!fb_dsp_irq_write16(&dsp,&pi,0xCC00500A,5)); /* reset */
    assert(!fb_dsp_irq_write16(&dsp,&pi,0xCC00500A,0x804)); /* init */
    assert(!fb_dsp_irq_write16(&dsp,&pi,0xCC005002,4)); /* mailbox */
    assert(flags==dsp.flags && masks==dsp.masks);
    assert(!fb_dsp_irq_raise(&dsp,&pi,1));
    puts("PASS: DSP 64 IRQ/mask combinations, PI propagation, selective W1C, held events, reset/unhalt/init rejected");
}
