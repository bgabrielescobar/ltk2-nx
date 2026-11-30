#pragma once
#include <cstring>

namespace fb {
struct RendererCapabilities {
    bool ext_coherent = false;
    bool arm_coherent = false;
    bool ext_noncoherent = false;
    void extension(const char* name) {
        if (!name) return;
        if (!std::strcmp(name, "GL_EXT_shader_framebuffer_fetch")) ext_coherent = true;
        if (!std::strcmp(name, "GL_ARM_shader_framebuffer_fetch")) arm_coherent = true;
        if (!std::strcmp(name, "GL_EXT_shader_framebuffer_fetch_non_coherent")) ext_noncoherent = true;
    }
    bool coherent() const { return ext_coherent || arm_coherent; }
    bool compatibility(bool force = false) const { return force || !coherent(); }
};
}
