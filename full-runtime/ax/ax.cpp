// SPDX-License-Identifier: GPL-2.0-or-later
#include "AX.h"
namespace gcrt {
namespace {
class LostKingdoms2AX final : public Microcode {
    DSP::HLE::DSPHLE facade;
    DSP::HLE::AXUCode model;
public:
    explicit LostKingdoms2AX(DspApi& api):facade(api),model(&facade,0x4e8a8b21){}
    const char* name() const override { return "AX GC4e8a8b21 (Dolphin-derived strict)"; }
    void start() override { model.Initialize(); }
    void mail(uint32_t m) override { model.HandleMail(m); }
};
}
Microcode* create_lk2_ax(DspApi& api) { return new LostKingdoms2AX(api); }
}
