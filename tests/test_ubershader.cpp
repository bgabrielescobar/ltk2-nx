// Ubershader equivalence: every program of a program list is drawn with its specialised fast
// fragment shader and with the ubershader (uber_shader.inc) from identical random inputs, and the
// pixels are compared. Usage: test-ubershader programs.list [more.list ...]
#include "starlet/gx/direct.hpp"
#include "starlet/gx/gles/program_list.hpp"

#include <EGL/egl.h>
#include <GLES3/gl31.h>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace starlet::gx {
bool fb_uber_supported(const DirectProgram&);
void fb_uber_config(const DirectProgram&, std::int32_t*);
std::string fb_uber_fragment_source(const DirectProgram&);
}
using namespace starlet::gx;

namespace {
constexpr int size = 64;
GLuint compile(GLenum type, const std::string& source) {
    GLuint s = glCreateShader(type);
    const char* text = source.c_str();
    glShaderSource(s, 1, &text, nullptr); glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096]; glGetShaderInfoLog(s, sizeof log, nullptr, log);
        std::fprintf(stderr, "compile failed:\n%s\n%s\n", log, source.c_str()); std::exit(1);
    }
    return s;
}
GLuint link(const std::string& vertex, const std::string& fragment) {
    GLuint p = glCreateProgram(), v = compile(GL_VERTEX_SHADER, vertex), f = compile(GL_FRAGMENT_SHADER, fragment);
    glAttachShader(p, v); glAttachShader(p, f); glLinkProgram(p);
    GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { char log[4096]; glGetProgramInfoLog(p, sizeof log, nullptr, log); std::fprintf(stderr, "link failed: %s\n", log); std::exit(1); }
    glDeleteShader(v); glDeleteShader(f);
    return p;
}
// A vertex shader with the interface of the game's vertex program, fed from attributes.
std::string test_vertex(const std::string& v) {
    std::string s = "#version 310 es\nlayout(location=0) in vec2 a_pos;\nlayout(location=1) in vec4 a_c0;\nlayout(location=2) in vec4 a_c1;\n";
    for (int i = 0; i < 8; ++i) s += "layout(location=" + std::to_string(3 + i) + ") in vec4 a_t" + std::to_string(i) + ";\n";
    for (int i = 0; i < 4; ++i) s += "layout(location=" + std::to_string(11 + i) + ") in vec4 a_r" + std::to_string(i) + ";\n";
    s += "out mediump vec4 gx_color0;\nout mediump vec4 gx_color1;\n";
    std::string body = "    gl_Position=vec4(a_pos,0.5,1.0);\n    gl_PointSize=1.0;\n    gx_color0=a_c0;\n    gx_color1=a_c1;\n";
    for (int i = 0; i < 8; ++i) {
        const auto n = std::to_string(i);
        const bool v2 = v.find("out vec2 gx_tex" + n + ";") != std::string::npos || v.find("out highp vec2 gx_tex" + n + ";") != std::string::npos;
        const bool v3 = v.find("out vec3 gx_tex" + n + ";") != std::string::npos || v.find("out highp vec3 gx_tex" + n + ";") != std::string::npos;
        if (v2) { s += "out highp vec2 gx_tex" + n + ";\n"; body += "    gx_tex" + n + "=a_t" + n + ".xy;\n"; }
        if (v3) { s += "out highp vec3 gx_tex" + n + ";\n"; body += "    gx_tex" + n + "=a_t" + n + ".xyz;\n"; }
    }
    if (v.find("out mediump vec4 gx_register0;") != std::string::npos)
        for (int i = 0; i < 4; ++i) {
            s += "flat out mediump vec4 gx_register" + std::to_string(i) + ";\n";
            body += "    gx_register" + std::to_string(i) + "=a_r" + std::to_string(i) + ";\n";
        }
    if (v.find(" gx_fog;") != std::string::npos) { s += "flat out highp float gx_fog;\n"; body += "    gx_fog=a_t0.w;\n"; }
    return s + "void main() {\n" + body + "}\n";
}
struct Uniforms {
    float registers[16], konst[16], scales[32], constant_alpha[3], fog[4], fog_color[3], fog_table[10], fog_center;
    int alpha_ref[2];
};
void set_uniforms(GLuint p, const Uniforms& u) {
    glUseProgram(p);
    auto loc = [p](const char* name) { return glGetUniformLocation(p, name); };
    glUniform4fv(loc("uGxTevRegisters"), 4, u.registers);
    glUniform4fv(loc("uGxTevKonst"), 4, u.konst);
    glUniform2fv(loc("uGxCoordinateScale"), 16, u.scales);
    glUniform2i(loc("uGxTevAlphaRef"), u.alpha_ref[0], u.alpha_ref[1]);
    const float bias[8] = {};
    glUniform1fv(loc("uGxSamplerBias"), 8, bias);
    glUniform3fv(loc("uGxConstantAlpha"), 1, u.constant_alpha);
    glUniform4fv(loc("uGxFog"), 1, u.fog);
    glUniform3fv(loc("uGxFogColor"), 1, u.fog_color);
    glUniform1f(loc("uGxFogCenter"), u.fog_center);
    glUniform1fv(loc("uGxFogTable"), 10, u.fog_table);
    for (int i = 0; i < 8; ++i) glUniform1i(loc(("uGxTexture" + std::to_string(i)).c_str()), i);
}
std::vector<unsigned char> draw(GLuint program, GLsizei points) {
    glClearColor(0.25f, 0.5f, 0.75f, 0.125f); glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(program); glDrawArrays(GL_POINTS, 0, points);
    std::vector<unsigned char> pixels(size * size * 4);
    glReadPixels(0, 0, size, size, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    return pixels;
}
}

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: test-ubershader programs.list...\n"); return 2; }
    auto display = eglGetPlatformDisplay(0x31dd, EGL_DEFAULT_DISPLAY, nullptr);
    assert(eglInitialize(display, nullptr, nullptr)); assert(eglBindAPI(EGL_OPENGL_ES_API));
    EGLint attributes[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                           EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    EGLConfig config; EGLint count;
    assert(eglChooseConfig(display, attributes, &config, 1, &count) && count == 1);
    EGLint version[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE}, extent[] = {EGL_WIDTH, size, EGL_HEIGHT, size, EGL_NONE};
    auto context = eglCreateContext(display, config, EGL_NO_CONTEXT, version);
    auto surface = eglCreatePbufferSurface(display, config, extent);
    assert(eglMakeCurrent(display, surface, surface, context));
    glViewport(0, 0, size, size);

    std::mt19937 rng(1234);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    // Points, one per pixel: position, two colours, eight coordinates, four registers.
    const GLsizei points = size * size;
    std::vector<float> data(std::size_t(points) * 62);
    for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
        float* d = data.data() + std::size_t(y * size + x) * 62;
        d[0] = (x + 0.5f) * 2.0f / size - 1.0f; d[1] = (y + 0.5f) * 2.0f / size - 1.0f;
        for (int i = 2; i < 62; ++i) d[i] = unit(rng);
        for (int t = 0; t < 8; ++t) { d[10 + t * 4 + 2] = 0.5f + unit(rng) * 1.5f; d[10 + t * 4 + 3] = unit(rng); }
    }
    GLuint vao, vbo;
    glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    glGenBuffers(1, &vbo); glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(data.size() * 4), data.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 62 * 4, nullptr);
    for (int a = 1; a < 15; ++a) {
        glEnableVertexAttribArray(GLuint(a));
        glVertexAttribPointer(GLuint(a), 4, GL_FLOAT, GL_FALSE, 62 * 4, reinterpret_cast<void*>(std::uintptr_t((2 + (a - 1) * 4) * 4)));
    }
    GLuint textures[8];
    glGenTextures(8, textures);
    for (int i = 0; i < 8; ++i) {
        std::vector<unsigned char> texels(32 * 32 * 4);
        for (auto& t : texels) t = static_cast<unsigned char>(rng() & 255);
        glActiveTexture(GL_TEXTURE0 + i); glBindTexture(GL_TEXTURE_2D, textures[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }

    std::set<std::string> seen;
    unsigned tested = 0, unsupported = 0, failed = 0;
    double worst_fraction = 0, fast_ms = 0, uber_ms = 0;
    for (int arg = 1; arg < argc; ++arg)
    for (auto words : read_program_list(argv[arg])) {
        std::uint32_t options = 0;
        if (words.size() == 103 && words[101] == batched_program_word && words[102] && !(words[102] & ~batched_options_mask)) {
            options = words.back(); words.pop_back();
        }
        const bool batched = words.size() == 102 && words.back() == batched_program_word;
        const bool instanced = words.size() == 102 && words.back() == instanced_program_word;
        if (batched || instanced) words.pop_back();
        State state; VertexLayout layout; std::uint8_t latched = 0;
        DirectProgramResult r;
        if (!direct_program_state(words, state, layout, &latched) ||
            !(r = plan_direct_program(state, layout, FramebufferFetch::none, DirectShading::fast, batched, batched ? 0 : latched, instanced, options)))
            continue;
        const auto& p = *r.program;
        if (!seen.insert(p.vertex + '\1' + p.fragment + '\1' + std::to_string(options)).second) continue;
        if (!fb_uber_supported(p)) { ++unsupported; continue; }
        // FB_UBER_TEST_LIMIT=n stops after n programs (driver dumps of one program).
        if (const char* limit = std::getenv("FB_UBER_TEST_LIMIT"); limit && tested >= unsigned(std::atoi(limit))) break;
        const auto vertex = test_vertex(p.vertex);
        const auto t0 = std::chrono::steady_clock::now();
        const GLuint fast = link(vertex, p.fragment);
        glFinish();
        const auto t1 = std::chrono::steady_clock::now();
        const GLuint uber = link(vertex, fb_uber_fragment_source(p));
        glFinish();
        const auto t2 = std::chrono::steady_clock::now();
        fast_ms += std::chrono::duration<double, std::milli>(t1 - t0).count();
        uber_ms = std::max(uber_ms, std::chrono::duration<double, std::milli>(t2 - t1).count());
        std::int32_t config[68];
        fb_uber_config(p, config);
        // Self-check of the comparison: FB_UBER_TEST_CORRUPT=1 swaps the first stage's colour inputs a and b.
        if (std::getenv("FB_UBER_TEST_CORRUPT")) config[4] = (config[4] & ~0xff) | ((config[4] & 15) << 4) | ((config[4] >> 4) & 15);
        unsigned bad_total = 0; int worst = 0;
        for (int round = 0; round < 4; ++round) {
            Uniforms u{};
            for (auto& v : u.registers) v = unit(rng);
            for (auto& v : u.konst) v = unit(rng);
            for (auto& v : u.scales) v = 0.5f + unit(rng) * 2.0f;
            for (auto& v : u.constant_alpha) v = unit(rng);
            u.constant_alpha[2] = float(round % 3);
            u.fog[0] = 0.3f + unit(rng); u.fog[1] = 1.5f + unit(rng); u.fog[2] = unit(rng); u.fog[3] = unit(rng) * 0.3f;
            for (auto& v : u.fog_color) v = unit(rng);
            for (auto& v : u.fog_table) v = 0.5f + unit(rng);
            u.fog_center = 32.0f;
            u.alpha_ref[0] = int(rng() & 255); u.alpha_ref[1] = int(rng() & 255);
            set_uniforms(fast, u); set_uniforms(uber, u);
            glUniform4iv(glGetUniformLocation(uber, "uGxUber"), 17, config);
            const auto a = draw(fast, points), b = draw(uber, points);
            for (int px = 0; px < size * size; ++px) {
                int diff = 0;
                for (int c = 0; c < 4; ++c) diff = std::max(diff, std::abs(int(a[px * 4 + c]) - int(b[px * 4 + c])));
                worst = std::max(worst, diff);
                if (diff > 2) ++bad_total;
            }
        }
        const double fraction = double(bad_total) / (4.0 * size * size);
        worst_fraction = std::max(worst_fraction, fraction);
        ++tested;
        // Quantized comparisons and alpha tests may flip at exact 8-bit boundaries; anything
        // beyond a few such pixels is a real difference.
        if (fraction > 0.01) {
            ++failed;
            std::fprintf(stderr, "MISMATCH program %u: %.2f%% pixels differ (max %d), stages %u\n%s\n", tested, fraction * 100.0, worst,
                         unsigned(p.tev.stage_count), p.fragment.c_str());
        }
        glDeleteProgram(fast); glDeleteProgram(uber);
    }
    std::printf("ubershader: %u programs compared, %u unsupported (indirect/Z texture), %u mismatched, worst %.3f%% pixels; "
                "link: specialised avg %.1f ms, ubershader max %.1f ms\n", tested, unsupported, failed, worst_fraction * 100.0,
                tested ? fast_ms / tested : 0.0, uber_ms);
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    return failed || !tested ? 1 : 0;
}
