#pragma once
// C++ inline storage keeps the GLES/SI adapters independent from runtime archive order.
extern "C" {
inline int fb_present_quality = 0;
inline int fb_present_widescreen = 0;
inline int fb_force_presentation = 0;
inline void (*fb_si_rumble_callback)(unsigned chan, int active) = nullptr;
}
