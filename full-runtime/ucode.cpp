// Runtime microcode selection: retain upstream models and add verified GR2E52 AX revision.
#include "gcrt/dsp.hpp"
#include "gcrt/jaudio.hpp"
#include "gcrt/runtime.hpp"
#include "ax/ax.hpp"
namespace gcrt {
Microcode* create_microcode(uint32_t hash, DspApi& api) {
    switch (hash) {
#ifndef LK2_SWITCH_ONLY
    case 0x64d75375: return create_jaudio_early(api);
    case 0x9a483303: return create_jasystem(api);
#endif
    case 0x64bc6168: return create_lk2_ax(api);
    default: fatal("DSP microcode %08x has no supported model", hash);
    }
}
}
