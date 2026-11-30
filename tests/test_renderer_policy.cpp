#include "renderer_policy.hpp"
#include <cassert>
#include <cstdio>
int main() {
    fb::RendererCapabilities caps;
    assert(caps.compatibility());
    caps.extension(nullptr);
    caps.extension("GL_EXT_shader_framebuffer_fetch_non_coherent");
    assert(caps.ext_noncoherent && !caps.coherent() && caps.compatibility());
    caps.extension("GL_EXT_shader_framebuffer_fetch_extra");
    assert(!caps.coherent());
    caps.extension("GL_EXT_shader_framebuffer_fetch");
    assert(caps.coherent() && !caps.compatibility() && caps.compatibility(true));
    fb::RendererCapabilities arm;
    arm.extension("GL_ARM_shader_framebuffer_fetch");
    assert(arm.coherent() && !arm.compatibility());
    std::puts("PASS renderer policy: exact extension tokens, coherent/noncoherent distinction, compatibility fallback");
}
