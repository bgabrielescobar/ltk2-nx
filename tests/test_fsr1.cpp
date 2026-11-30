#include <starlet/gx/gles/renderer.hpp>
#include "draw_fixture.hpp"
#include "presentation_options.h"
#include <EGL/egl.h>
#include <GLES3/gl31.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace starlet::gx;

static std::vector<uint8_t> read_default_fb(int w, int h) {
    std::vector<uint8_t> out(size_t(w) * size_t(h) * 4u);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
    assert(glGetError() == GL_NO_ERROR);
    return out;
}

int main() {
    auto display = eglGetPlatformDisplay(0x31dd, EGL_DEFAULT_DISPLAY, nullptr);
    assert(eglInitialize(display, nullptr, nullptr));
    assert(eglBindAPI(EGL_OPENGL_ES_API));
    EGLint attributes[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    EGLConfig config;
    EGLint count = 0;
    assert(eglChooseConfig(display, attributes, &config, 1, &count) && count == 1);
    EGLint version[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE};
    EGLint extent[] = {EGL_WIDTH, 1280, EGL_HEIGHT, 720, EGL_NONE};
    auto context = eglCreateContext(display, config, EGL_NO_CONTEXT, version);
    auto surface = eglCreatePbufferSurface(display, config, extent);
    assert(context != EGL_NO_CONTEXT && surface != EGL_NO_SURFACE);
    assert(eglMakeCurrent(display, surface, surface, context));

    GlesLimits limits;
    limits.direct.shading = DirectShading::fast;
    limits.direct.background_programs = false;
    GlesRenderer renderer(limits);

    test::Fixture fixture;
    fixture.full_opaque_quad();
    const float corners[4][2] = {{120, 80}, {520, 120}, {480, 380}, {160, 340}};
    for (unsigned i = 0; i < 4; ++i) {
        for (unsigned c = 0; c < 2; ++c) {
            uint32_t bits; std::memcpy(&bits, &corners[i][c], 4);
            for (unsigned b = 0; b < 4; ++b) fixture.vertices[i * 32 + c * 4 + b] = uint8_t(bits >> (24 - b * 8));
        }
    }
    renderer.clear({12, 24, 52});
    struct DrawSink final : CommandSink {
        GlesRenderer& r;
        explicit DrawSink(GlesRenderer& v) : r(v) {}
        bool draw(const State& s, const Draw& d, MemoryReader& m) override { r.draw_direct(s, d, m); return true; }
        bool bp_write(const State&, uint8_t, uint32_t) override { return true; }
        bool invalidate_vertices() override { return true; }
    } sink(renderer);
    Decoder decoder(fixture.memory, sink);
    const auto& ref = fixture.decoder.state();
    for (unsigned r : {0x50, 0x60, 0x70, 0x80}) { assert(decoder.write_u8(8)); assert(decoder.write_u8(r)); assert(decoder.write_u32(ref.cp(r))); }
    auto xf = [&](unsigned r) { assert(decoder.write_u8(0x10)); assert(decoder.write_u32(r)); assert(decoder.write_u32(ref.xf(r))); };
    for (unsigned row : {0u, 60u}) for (unsigned n = 0; n < 12; ++n) xf(row * 4 + n);
    for (unsigned r : {0x1018, 0x1009, 0x100e, 0x1010, 0x103f, 0x1040, 0x1041, 0x1026}) xf(r);
    for (unsigned r = 0x101a; r < 0x1026; ++r) xf(r);
    for (unsigned r : {0x20, 0x21, 0x59, 0x00, 0x40, 0x41, 0x44, 0xf3, 0xc0, 0xc1, 0x28, 0xf6, 0xf7, 0x32, 0x33, 0x83, 0x87, 0x8b, 0x97}) {
        assert(decoder.write_u8(0x61)); assert(decoder.write_u32((r << 24) | ref.bp(r)));
    }
    std::vector<uint8_t> stream = {0x80, 0, 4};
    stream.insert(stream.end(), fixture.vertices.begin(), fixture.vertices.end());
    assert(decoder.feed({stream.data(), stream.size()}));
    assert(decoder.finish());

    DisplayCopy copy{};
    copy.efb = limits.efb;
    copy.x = 0; copy.y = 0; copy.width = 640; copy.height = 456;
    copy.stride = 640 * 2;
    copy.filter = {0, 64, 0};
    copy.clear = std::nullopt;
    const size_t xfb_bytes = display_copy_bytes(copy);
    std::vector<uint8_t> xfb_raw(xfb_bytes + 64, 0);
    uint8_t* xfb = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(xfb_raw.data()) + 31u) & ~uintptr_t(31u));
    renderer.copy_display(copy, xfb, xfb_bytes);
    FramebufferView view{{xfb, xfb_bytes}, 640, 456, copy.stride};

    fb_force_presentation = 1;
    std::vector<uint8_t> nearest_fb, fsr_fb;
    for (int mode : {0, 1, 2, 3, 0, 3}) {
        fb_present_quality = mode;
        const bool ok = renderer.present_framebuffer(view, 1280, 720);
        assert(ok);
        assert(glGetError() == GL_NO_ERROR);
        auto pixels = read_default_fb(1280, 720);
        // Verify central 4:3 active area (x=160..1120) is non-black and non-uniform.
        bool bright = false, varied = false;
        uint8_t r0 = pixels[(360 * 1280 + 640) * 4 + 0];
        uint8_t g0 = pixels[(360 * 1280 + 640) * 4 + 1];
        uint8_t b0 = pixels[(360 * 1280 + 640) * 4 + 2];
        for (int y = 60; y < 660; y += 8) {
            for (int x = 200; x < 1080; x += 8) {
                const uint8_t* p = pixels.data() + (y * 1280 + x) * 4;
                if (p[0] > 40 || p[1] > 40 || p[2] > 40) bright = true;
                if (p[0] != r0 || p[1] != g0 || p[2] != b0) varied = true;
            }
        }
        assert(bright);
        assert(varied);
        if (mode == 0) nearest_fb = pixels;
        if (mode == 3) fsr_fb = pixels;
    }
    // Resize FSR intermediate target to 1920x1080, test 16:9 widescreen fill, and restore 4:3 720p.
    fb_present_quality = 3;
    assert(renderer.present_framebuffer(view, 1920, 1080));
    assert(glGetError() == GL_NO_ERROR);
    fb_present_widescreen = 1;
    assert(renderer.present_framebuffer(view, 1280, 720));
    assert(glGetError() == GL_NO_ERROR);
    {
        auto wide = read_default_fb(1280, 720);
        // Pillarboxed left edge (x=20) must now be non-black in 16:9 fill mode!
        const uint8_t* edge = wide.data() + (360 * 1280 + 20) * 4;
        assert(edge[0] > 0 || edge[1] > 0 || edge[2] > 0);
    }
    fb_present_widescreen = 0;
    assert(renderer.present_framebuffer(view, 1280, 720));
    assert(glGetError() == GL_NO_ERROR);
    // FSR 1 output should remain closely aligned to reference while smoothly reconstructing edges.
    double sum_diff = 0.0;
    size_t count_px = 0;
    for (int y = 0; y < 720; ++y) {
        for (int x = 160; x < 1120; ++x) {
            const size_t idx = (size_t(y) * 1280 + x) * 4;
            for (int c = 0; c < 3; ++c) sum_diff += std::abs(int(fsr_fb[idx + c]) - int(nearest_fb[idx + c]));
            count_px += 3;
        }
    }
    const double mean_diff = sum_diff / double(count_px);
    std::printf("FSR1_TEST mean_abs_diff_vs_nearest=%.3f/255 gl_err=0\n", mean_diff);
    assert(mean_diff < 25.0);

    fb_force_presentation = 0;
    fb_present_quality = 0;
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);
    std::puts("PASS fsr1: EASU+RCAS shaders compile/link, render cleanly at 720p and 1080p resize with zero GL errors");
    return 0;
}
