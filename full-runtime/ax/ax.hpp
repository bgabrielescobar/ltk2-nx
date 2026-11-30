// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "gcrt/dsp.hpp"
namespace gcrt {
// Exact identified GameCube AX revision for Lost Kingdoms II (GR2E52 rev0):
// IRAM 0x8016D080 (6624 bytes), Dolphin HashEctor 4e8a8b21, FNV-1a 64bc6168.
Microcode* create_lk2_ax(DspApi& api);
}
