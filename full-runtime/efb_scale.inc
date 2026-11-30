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
extern "C" {
struct FbEfbScale {
    int s = 1;
    GLuint fb = 0, color_fb = 0, strip_fb = 0;                       // the scaled EFB framebuffers
    GLuint color = 0, depth = 0, strip_color = 0, strip_depth = 0;    // their scaled textures
    GLuint shadow_fb = 0, shadow_color_fb = 0, shadow_strip_fb = 0;  // native-size resolves
    GLuint shadow_color = 0, shadow_depth = 0, shadow_strip_color = 0, shadow_strip_depth = 0;
    int width = 640, height = 0, strip_height = 0;                   // native sizes
    unsigned dirty = 3;      // bit 0: frame drawn since its resolve; bit 1: strip
    int raw = 0;             // > 0: texture binds of EFB textures stay on the scaled textures
    unsigned long long resolves = 0;
};
FbEfbScale* fb_efb_scale_state();
}
namespace fb_efb {
inline FbEfbScale& st() { return *fb_efb_scale_state(); }
inline bool active() { const auto& s = st(); return s.s > 1 && s.fb; }
inline bool is_efb_fb(GLuint f) { const auto& s = st(); return f && (f == s.fb || f == s.color_fb || f == s.strip_fb); }
inline GLuint bound(GLenum which) { GLint v = 0; glGetIntegerv(which, &v); return GLuint(v); }
inline void mark() { if (active()) st().dirty = 3; }
// Native-size copy of the frame (strip = false) or strip target, if drawn since the last one.
inline void resolve(bool strip) {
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
    glBlitFramebuffer(0, 0, s.width * s.s, h * s.s, 0, 0, s.width, h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    s.dirty &= ~bit;
    ++s.resolves;
}
// The shadow framebuffer standing for an EFB read framebuffer (resolved first).
inline GLuint shadow_for(GLuint f) {
    auto& s = st();
    if (f == s.strip_fb) { resolve(true); return s.shadow_strip_fb; }
    resolve(false);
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
    glBindFramebuffer(GL_READ_FRAMEBUFFER, shadow_for(read));
    glReadPixels(x, y, w, h, format, type, data);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
}
inline void CopyTexSubImage2D(GLenum target, GLint level, GLint xo, GLint yo, GLint x, GLint y, GLsizei w, GLsizei h) {
    const GLuint read = active() ? bound(GL_READ_FRAMEBUFFER_BINDING) : 0;
    if (!is_efb_fb(read)) { glCopyTexSubImage2D(target, level, xo, yo, x, y, w, h); return; }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, shadow_for(read));
    glCopyTexSubImage2D(target, level, xo, yo, x, y, w, h);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
}
inline void BlitFramebuffer(GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1,
                            GLbitfield mask, GLenum filter) {
    if (!active()) { glBlitFramebuffer(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, mask, filter); return; }
    const bool from = is_efb_fb(bound(GL_READ_FRAMEBUFFER_BINDING)), into = is_efb_fb(bound(GL_DRAW_FRAMEBUFFER_BINDING));
    const int k = st().s;
    if (from) { sx0 *= k; sy0 *= k; sx1 *= k; sy1 *= k; if (!into && mask == GL_COLOR_BUFFER_BIT) filter = GL_LINEAR; }
    if (into) { dx0 *= k; dy0 *= k; dx1 *= k; dy1 *= k; mark(); }
    glBlitFramebuffer(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, mask, filter);
}
inline void BindTexture(GLenum target, GLuint texture) {
    if (target == GL_TEXTURE_2D && texture && active() && !st().raw) {
        auto& s = st();
        if (texture == s.color) { resolve(false); texture = s.shadow_color; }
        else if (texture == s.depth) { resolve(false); texture = s.shadow_depth; }
        else if (texture == s.strip_color) { resolve(true); texture = s.shadow_strip_color; }
        else if (texture == s.strip_depth) { resolve(true); texture = s.shadow_strip_depth; }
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
#define glClear(...) (fb_efb::mark(), ::glClear(__VA_ARGS__))
