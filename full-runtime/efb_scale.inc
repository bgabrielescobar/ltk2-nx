// 0.8.27: internal resolution (Extra > Video > Resolucion interna 1x/2x/3x, applied at start).
// Inserted by prepare_gx.py into the private copies of Starlet's gles/renderer.cpp (with
// FB_EFB_SCALE_DEFINE) and gles/direct.cpp, before their own code.
//
// The EFB colour/depth targets (frame and strip below it) are allocated s times larger and every
// viewport and scissor set while one of them is the draw framebuffer is multiplied by s, so the
// game's draws and clears render at s x 640 by s x rows. Everything that reads the EFB keeps its
// native coordinates: a glReadPixels, glCopyTexSubImage2D or texture bind of an EFB target first
// resolves it (box-filtered colour, nearest depth) into native-size shadow targets and reads those;
// a blit out of the EFB scales its source rectangle and filters linearly. EFB copies, peeks, depth
// reads and snapshots therefore see what they saw at 1x. The display (XFB) copy alone samples the
// large colour texture (raw binds) and keeps s x resolution up to presentation.
#include <GLES3/gl32.h>
#include <cstdlib>
extern "C" {
struct FbEfbScale {
    int s = 1;
    GLuint fb = 0, color_fb = 0, strip_fb = 0;                       // the scaled EFB framebuffers
    GLuint color = 0, depth = 0, strip_color = 0, strip_depth = 0;    // their scaled textures
    GLuint shadow_fb = 0, shadow_color_fb = 0, shadow_strip_fb = 0;  // native-size resolves
    GLuint shadow_color = 0, shadow_depth = 0, shadow_strip_color = 0, shadow_strip_depth = 0;
    int width = 640, height = 0, strip_height = 0;                   // native sizes
    unsigned dirty = 15;     // bit 0: frame color, 1: strip color, 2: frame depth, 3: strip depth
    int raw = 0;             // > 0: texture binds of EFB textures stay on the scaled textures
    unsigned long long resolves = 0;
    unsigned long long color_resolves = 0;
    unsigned long long depth_resolves = 0;
    unsigned long long skipped_marks = 0;
    unsigned long long subrect_resolves = 0;
    GLuint depth_prog = 0, depth_vao = 0;
    GLint depth_scale_loc = -1;
    bool depth_init = false;
    int exact_dirty_mode = -1; // 1 = legacy unconditional dirty=15 (exact-efb-dirty.flag)
    int full_resolve_mode = -1; // 1 = always full-screen color resolve (full-efb-resolve.flag)
};
FbEfbScale* fb_efb_scale_state();
void fb_efb_resolve_stats(unsigned long long* out);
}
namespace fb_efb {
inline FbEfbScale& st() { return *fb_efb_scale_state(); }
inline bool active() { const auto& s = st(); return s.s > 1 && s.fb; }
inline bool is_efb_fb(GLuint f) { const auto& s = st(); return f && (f == s.fb || f == s.color_fb || f == s.strip_fb); }
inline GLuint bound(GLenum which) { GLint v = 0; glGetIntegerv(which, &v); return GLuint(v); }
inline bool legacy_dirty(FbEfbScale& s) {
    if (s.exact_dirty_mode < 0) {
        const char* env = std::getenv("FB_EFB_EXACT_DIRTY");
        s.exact_dirty_mode = (env && env[0] == '1') ? 1 : 0;
    }
    return s.exact_dirty_mode != 0;
}
inline void mark_draw() {
    if (!active()) return;
    auto& s = st();
    if (legacy_dirty(s)) { s.dirty = 15; return; }
    const GLuint draw = bound(GL_DRAW_FRAMEBUFFER_BINDING);
    if (!draw) { ++s.skipped_marks; return; }
    if (draw == s.fb) {
        if ((s.dirty & 5u) == 5u) return;
        GLboolean cm[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
        glGetBooleanv(GL_COLOR_WRITEMASK, cm);
        if (cm[0] || cm[1] || cm[2] || cm[3]) s.dirty |= 1u;
        GLboolean dm = GL_TRUE;
        glGetBooleanv(GL_DEPTH_WRITEMASK, &dm);
        if (dm) s.dirty |= 4u;
    } else if (draw == s.color_fb) {
        s.dirty |= 1u;
    } else if (draw == s.strip_fb) {
        if ((s.dirty & 10u) == 10u) return;
        GLboolean cm[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
        glGetBooleanv(GL_COLOR_WRITEMASK, cm);
        if (cm[0] || cm[1] || cm[2] || cm[3]) s.dirty |= 2u;
        GLboolean dm = GL_TRUE;
        glGetBooleanv(GL_DEPTH_WRITEMASK, &dm);
        if (dm) s.dirty |= 8u;
    } else {
        ++s.skipped_marks;
    }
}
inline void mark_clear(GLbitfield mask) {
    if (!active()) return;
    auto& s = st();
    if (legacy_dirty(s)) { s.dirty = 15; return; }
    const GLuint draw = bound(GL_DRAW_FRAMEBUFFER_BINDING);
    if (draw == s.fb) {
        if (mask & GL_COLOR_BUFFER_BIT) s.dirty |= 1u;
        if (mask & GL_DEPTH_BUFFER_BIT) s.dirty |= 4u;
    } else if (draw == s.color_fb) {
        if (mask & GL_COLOR_BUFFER_BIT) s.dirty |= 1u;
    } else if (draw == s.strip_fb) {
        if (mask & GL_COLOR_BUFFER_BIT) s.dirty |= 2u;
        if (mask & GL_DEPTH_BUFFER_BIT) s.dirty |= 8u;
    } else {
        ++s.skipped_marks;
    }
}
inline void mark() { mark_draw(); }
inline void init_depth_resolver(FbEfbScale& s) {
    if (s.depth_init) return;
    s.depth_init = true;
    const char* blit_env = std::getenv("FB_DEPTH_RESOLVE_BLIT");
    if (blit_env && blit_env[0] == '1') return;
    static const char* vs_src = "#version 310 es\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.0-1.0,0.0,1.0);}";
    static const char* fs_src = "#version 310 es\nprecision highp float;\nuniform sampler2D uDepth;\nuniform int uScale;\nvoid main(){gl_FragDepth=texelFetch(uDepth,ivec2(gl_FragCoord.xy)*uScale,0).r;}";
    const GLuint vs = glCreateShader(GL_VERTEX_SHADER), fs = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(vs, 1, &vs_src, nullptr); glCompileShader(vs);
    glShaderSource(fs, 1, &fs_src, nullptr); glCompileShader(fs);
    const GLuint prog = glCreateProgram();
    glAttachShader(prog, vs); glAttachShader(prog, fs); glLinkProgram(prog);
    glDeleteShader(vs); glDeleteShader(fs);
    GLint ok = 0; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) { glDeleteProgram(prog); return; }
    const GLuint prev_prog = bound(GL_CURRENT_PROGRAM);
    glUseProgram(prog);
    glUniform1i(glGetUniformLocation(prog, "uDepth"), 0);
    s.depth_scale_loc = glGetUniformLocation(prog, "uScale");
    glUseProgram(prev_prog);
    glGenVertexArrays(1, &s.depth_vao);
    s.depth_prog = prog;
}
// Native-size colour copy of the frame (strip = false) or strip target, if drawn since last resolve.
inline void resolve_color(bool strip) {
    auto& s = st();
    const unsigned bit = strip ? 2u : 1u;
    if (!(s.dirty & bit)) return;
    const GLuint read = bound(GL_READ_FRAMEBUFFER_BINDING), draw = bound(GL_DRAW_FRAMEBUFFER_BINDING);
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    const int h = strip ? s.strip_height : s.height;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, strip ? s.strip_fb : s.fb);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, strip ? s.shadow_strip_fb : s.shadow_fb);
    glBlitFramebuffer(0, 0, s.width * s.s, h * s.s, 0, 0, s.width, h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    s.dirty &= ~bit;
    ++s.color_resolves;
    ++s.resolves;
}
// Sub-rectangle color resolve for EFB-to-texture copies (resident_pass): resolves only the copied
// EFB region instead of the full 1280x960 / 1920x1440 frame when a scene (e.g. water/fountain)
// performs many small EFB texture copies per frame.
inline void bind_copy_color_rect(GLuint tex, int efb_x, int efb_y, int efb_w, int efb_h, bool filtered) {
    auto& s = st();
    if (!active() || s.raw || tex != s.color) {
        glBindTexture(GL_TEXTURE_2D, tex);
        return;
    }
    if (s.full_resolve_mode < 0) {
        const char* env = std::getenv("FB_EFB_FULL_RESOLVE");
        s.full_resolve_mode = (env && env[0] == '1') ? 1 : 0;
    }
    if (s.full_resolve_mode || !(s.dirty & 1u) || s.width <= 0 || s.height <= 0) {
        resolve_color(false);
        glBindTexture(GL_TEXTURE_2D, s.shadow_color);
        return;
    }
    const int pad = filtered ? 1 : 0;
    int gx0 = efb_x; if (gx0 < 0) gx0 = 0;
    int gx1 = efb_x + efb_w; if (gx1 > s.width) gx1 = s.width;
    int gy0 = s.height - (efb_y + efb_h) - pad; if (gy0 < 0) gy0 = 0;
    int gy1 = s.height - efb_y + pad; if (gy1 > s.height) gy1 = s.height;
    if (gx0 >= gx1 || gy0 >= gy1 || (gx0 == 0 && gy0 == 0 && gx1 == s.width && gy1 == s.height)) {
        resolve_color(false);
        glBindTexture(GL_TEXTURE_2D, s.shadow_color);
        return;
    }
    const GLuint read = bound(GL_READ_FRAMEBUFFER_BINDING), draw = bound(GL_DRAW_FRAMEBUFFER_BINDING);
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, s.fb);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s.shadow_fb);
    glBlitFramebuffer(gx0 * s.s, gy0 * s.s, gx1 * s.s, gy1 * s.s, gx0, gy0, gx1, gy1, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    // Keep dirty bit 0 set: pixels outside [gx0..gx1, gy0..gy1] remain unresolved.
    ++s.subrect_resolves;
    ++s.color_resolves;
    ++s.resolves;
    ++s.raw;
    glBindTexture(GL_TEXTURE_2D, s.shadow_color);
    --s.raw;
}
// Native-size depth copy of the frame or strip target. Uses a fullscreen depth shader so deko3d
// (where Tegra 2D engine cannot blit scaled Z24S8) resolves depth accurately at 2x/3x.
inline void resolve_depth(bool strip) {
    auto& s = st();
    const unsigned bit = strip ? 8u : 4u;
    if (!(s.dirty & bit)) return;
    init_depth_resolver(s);
    const int h = strip ? s.strip_height : s.height;
    if (s.depth_prog) {
        const GLuint prev_draw = bound(GL_DRAW_FRAMEBUFFER_BINDING);
        const GLuint prev_prog = bound(GL_CURRENT_PROGRAM);
        const GLuint prev_vao = bound(GL_VERTEX_ARRAY_BINDING);
        const GLuint prev_active = bound(GL_ACTIVE_TEXTURE);
        GLint prev_vp[4]{}; glGetIntegerv(GL_VIEWPORT, prev_vp);
        const GLboolean prev_scissor = glIsEnabled(GL_SCISSOR_TEST);
        const GLboolean prev_depth_test = glIsEnabled(GL_DEPTH_TEST);
        const GLboolean prev_cull = glIsEnabled(GL_CULL_FACE);
        const GLboolean prev_blend = glIsEnabled(GL_BLEND);
        GLint prev_depth_func = GL_LESS; glGetIntegerv(GL_DEPTH_FUNC, &prev_depth_func);
        GLboolean prev_depth_mask = GL_TRUE; glGetBooleanv(GL_DEPTH_WRITEMASK, &prev_depth_mask);
        GLboolean prev_color_mask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE}; glGetBooleanv(GL_COLOR_WRITEMASK, prev_color_mask);
        glActiveTexture(GL_TEXTURE0);
        const GLuint prev_tex0 = bound(GL_TEXTURE_BINDING_2D);
        const GLuint prev_samp0 = bound(GL_SAMPLER_BINDING);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_ALWAYS);
        glDepthMask(GL_TRUE);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, strip ? s.shadow_strip_fb : s.shadow_fb);
        glViewport(0, 0, s.width, h);
        glUseProgram(s.depth_prog);
        glUniform1i(s.depth_scale_loc, s.s);
        glBindVertexArray(s.depth_vao);
        glBindSampler(0, 0);
        glBindTexture(GL_TEXTURE_2D, strip ? s.strip_depth : s.depth);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindTexture(GL_TEXTURE_2D, prev_tex0);
        glBindSampler(0, prev_samp0);
        glActiveTexture(prev_active);
        glBindVertexArray(prev_vao);
        glUseProgram(prev_prog);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, prev_draw);
        glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
        glColorMask(prev_color_mask[0], prev_color_mask[1], prev_color_mask[2], prev_color_mask[3]);
        glDepthMask(prev_depth_mask);
        glDepthFunc(GLenum(prev_depth_func));
        if (!prev_depth_test) glDisable(GL_DEPTH_TEST);
        if (prev_cull) glEnable(GL_CULL_FACE);
        if (prev_blend) glEnable(GL_BLEND);
        if (prev_scissor) glEnable(GL_SCISSOR_TEST);
    } else {
        const GLuint read = bound(GL_READ_FRAMEBUFFER_BINDING), draw = bound(GL_DRAW_FRAMEBUFFER_BINDING);
        const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
        glDisable(GL_SCISSOR_TEST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, strip ? s.strip_fb : s.fb);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, strip ? s.shadow_strip_fb : s.shadow_fb);
        glBlitFramebuffer(0, 0, s.width * s.s, h * s.s, 0, 0, s.width, h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw);
        if (scissor) glEnable(GL_SCISSOR_TEST);
    }
    s.dirty &= ~bit;
    ++s.depth_resolves;
    ++s.resolves;
}
inline void resolve(bool strip) { resolve_color(strip); resolve_depth(strip); }
// The shadow framebuffer standing for an EFB read framebuffer (resolved first).
inline GLuint shadow_for(GLuint f, bool need_depth = false) {
    auto& s = st();
    if (f == s.strip_fb) { resolve_color(true); if (need_depth) resolve_depth(true); return s.shadow_strip_fb; }
    resolve_color(false);
    if (need_depth) resolve_depth(false);
    return f == s.color_fb ? s.shadow_color_fb : s.shadow_fb;
}
inline void Viewport(GLint x, GLint y, GLsizei w, GLsizei h) {
    if (active() && is_efb_fb(bound(GL_DRAW_FRAMEBUFFER_BINDING))) { const int k = st().s; glViewport(x * k, y * k, w * k, h * k); }
    else glViewport(x, y, w, h);
}
inline void Scissor(GLint x, GLint y, GLsizei w, GLsizei h) {
    if (active() && is_efb_fb(bound(GL_DRAW_FRAMEBUFFER_BINDING))) { const int k = st().s; glScissor(x * k, y * k, w * k, h * k); }
    else glScissor(x, y, w, h);
}
inline void ReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void* data) {
    const GLuint read = active() ? bound(GL_READ_FRAMEBUFFER_BINDING) : 0;
    if (!is_efb_fb(read)) { glReadPixels(x, y, w, h, format, type, data); return; }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, shadow_for(read, format == GL_DEPTH_COMPONENT));
    glReadPixels(x, y, w, h, format, type, data);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
}
inline void CopyTexSubImage2D(GLenum target, GLint level, GLint xo, GLint yo, GLint x, GLint y, GLsizei w, GLsizei h) {
    const GLuint read = active() ? bound(GL_READ_FRAMEBUFFER_BINDING) : 0;
    if (!is_efb_fb(read)) { glCopyTexSubImage2D(target, level, xo, yo, x, y, w, h); return; }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, shadow_for(read, false));
    glCopyTexSubImage2D(target, level, xo, yo, x, y, w, h);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
}
inline void BlitFramebuffer(GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1,
                            GLbitfield mask, GLenum filter) {
    if (!active()) { glBlitFramebuffer(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, mask, filter); return; }
    const bool from = is_efb_fb(bound(GL_READ_FRAMEBUFFER_BINDING)), into = is_efb_fb(bound(GL_DRAW_FRAMEBUFFER_BINDING));
    const int k = st().s;
    if (from) { sx0 *= k; sy0 *= k; sx1 *= k; sy1 *= k; if (!into && mask == GL_COLOR_BUFFER_BIT) filter = GL_LINEAR; }
    if (into) { dx0 *= k; dy0 *= k; dx1 *= k; dy1 *= k; mark_clear(mask); }
    glBlitFramebuffer(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, mask, filter);
}
inline void BindTexture(GLenum target, GLuint texture) {
    if (target == GL_TEXTURE_2D && texture && active() && !st().raw) {
        auto& s = st();
        if (texture == s.color) { resolve_color(false); texture = s.shadow_color; }
        else if (texture == s.depth) { resolve_depth(false); texture = s.shadow_depth; }
        else if (texture == s.strip_color) { resolve_color(true); texture = s.shadow_strip_color; }
        else if (texture == s.strip_depth) { resolve_depth(true); texture = s.shadow_strip_depth; }
    }
    glBindTexture(target, texture);
}
} // namespace fb_efb
#ifdef FB_EFB_SCALE_DEFINE
#include <cstdio>
#include <vector>
extern "C" {
int fb_efb_scale = 1; // set by the frontend before the renderer is created
FbEfbScale* fb_efb_scale_state() { static FbEfbScale s; return &s; }
void fb_efb_resolve_stats(unsigned long long* out) {
    const auto& s = fb_efb::st();
    out[0] = s.color_resolves;
    out[1] = s.depth_resolves;
    out[2] = s.skipped_marks;
    out[3] = s.subrect_resolves;
}
// Host check: writes the scaled EFB frame as a PPM (the image the display copy samples).
void fb_efb_debug_dump(const char* path) {
    auto& s = fb_efb::st();
    if (!fb_efb::active()) return;
    const int w = s.width * s.s, h = s.height * s.s;
    std::vector<unsigned char> pixels(std::size_t(w) * h * 4);
    const GLuint read = fb_efb::bound(GL_READ_FRAMEBUFFER_BINDING);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, s.fb);
    glPixelStorei(GL_PACK_ALIGNMENT, 1); glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
    if (FILE* f = std::fopen(path, "wb")) {
        std::fprintf(f, "P6\n%d %d\n255\n", w, h);
        for (int y = h - 1; y >= 0; --y) for (int x = 0; x < w; ++x) std::fwrite(&pixels[(std::size_t(y) * w + x) * 4], 1, 3, f);
        std::fclose(f);
    }
}
}
#endif
// Calls of the including file go through the wrappers; draws and clears mark the EFB drawn.
#define glViewport fb_efb::Viewport
#define glScissor fb_efb::Scissor
#define glReadPixels fb_efb::ReadPixels
#define glCopyTexSubImage2D fb_efb::CopyTexSubImage2D
#define glBlitFramebuffer fb_efb::BlitFramebuffer
#define glBindTexture fb_efb::BindTexture
#define glDrawArrays(...) (fb_efb::mark(), ::glDrawArrays(__VA_ARGS__))
#define glDrawElements(...) (fb_efb::mark(), ::glDrawElements(__VA_ARGS__))
#define glDrawArraysInstanced(...) (fb_efb::mark(), ::glDrawArraysInstanced(__VA_ARGS__))
#define glDrawElementsInstanced(...) (fb_efb::mark(), ::glDrawElementsInstanced(__VA_ARGS__))
#define glDrawRangeElements(...) (fb_efb::mark(), ::glDrawRangeElements(__VA_ARGS__))
#define glDrawElementsBaseVertex(...) (fb_efb::mark(), ::glDrawElementsBaseVertex(__VA_ARGS__))
#define glClear(mask) (fb_efb::mark_clear(mask), ::glClear(mask))
