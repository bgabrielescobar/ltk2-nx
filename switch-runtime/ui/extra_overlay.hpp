#pragma once
#include "../../full-runtime/extra_options.hpp"
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace fb {
struct ExtraOverlayVertex {
    float x, y, u, v, r, g, b, a;
};
void extra_overlay_atlas(const std::uint8_t*& pixels, std::uint32_t& width, std::uint32_t& height);
void build_extra_overlay_ndc(const ExtraMenu&, float fps, int width, int height,
                             bool save_error, std::string_view status_banner,
                             const char* stats, std::vector<ExtraOverlayVertex>& out);
class ExtraOverlay {
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend void build_extra_overlay_ndc(const ExtraMenu&, float, int, int, bool,
                                        std::string_view, const char*,
                                        std::vector<ExtraOverlayVertex>&);
public:
    ExtraOverlay();
    ~ExtraOverlay();
    // stats: optional CPU/GPU/RAM telemetry beside FPS; status_banner: optional top-right pill (e.g. Turbo).
    void render(const ExtraMenu&, float fps, int width, int height, bool save_error = false,
                const char* stats = nullptr, std::string_view status_banner = {});
};
}
