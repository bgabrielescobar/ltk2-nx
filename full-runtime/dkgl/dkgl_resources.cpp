// dkgl resources: buffers, textures, samplers, framebuffers, vertex arrays, sync, state queries.
#include "dkgl_context.hpp"

#include <algorithm>
#include <cstring>

namespace dkgl {
DkDevice device();
void free_image_descriptor_later(uint32_t);

Heap& buffer_heap() {
    static Heap h(DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, 32u << 20);
    return h;
}
Heap& image_heap() {
    static Heap h(DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, 64u << 20);
    return h;
}

Texture* texture(GLuint n) { auto it = ctx().textures.find(n); return it == ctx().textures.end() ? nullptr : it->second.get(); }
Buffer* buffer(GLuint n) { auto it = ctx().buffers.find(n); return it == ctx().buffers.end() ? nullptr : it->second.get(); }
Framebuffer* framebuffer(GLuint n) { auto it = ctx().framebuffers.find(n); return it == ctx().framebuffers.end() ? nullptr : it->second.get(); }


static DkImageFormat format_of(GLenum internal, bool& depth) {
    depth = false;
    switch (internal) {
    case GL_RGBA8: case GL_RGBA: return DkImageFormat_RGBA8_Unorm;
    case GL_R8: case GL_RED: case GL_ALPHA: case GL_LUMINANCE: return DkImageFormat_R8_Unorm;
    case GL_RG8: return DkImageFormat_RG8_Unorm;
    case GL_DEPTH_COMPONENT24: case GL_DEPTH24_STENCIL8: case GL_DEPTH_COMPONENT: depth = true; return DkImageFormat_Z24S8;
    case GL_DEPTH_COMPONENT32F: depth = true; return DkImageFormat_ZF32;
    case GL_DEPTH_COMPONENT16: depth = true; return DkImageFormat_Z16;
    default: log("dkgl: unsupported texture format 0x%x, using RGBA8\n", internal); return DkImageFormat_RGBA8_Unorm;
    }
}

void destroy_texture_storage(Texture& t) {
    if (t.memory) release_later(image_heap(), t.memory);
    t.memory = {};
    if (t.descriptor) free_image_descriptor_later(t.descriptor);
    t.descriptor = 0;
    t.levels = 0;
}

void create_texture_storage(Texture& t, GLenum internal, uint32_t w, uint32_t h, uint32_t levels) {
    destroy_texture_storage(t);
    bool depth;
    t.format = format_of(internal, depth);
    t.depth = depth;
    t.internal = internal;
    t.width = std::max(1u, w); t.height = std::max(1u, h); t.levels = std::max(1u, levels);
    DkImageLayoutMaker lm;
    dkImageLayoutMakerDefaults(&lm, device());
    // Every image may be rendered to, blitted or copied (EFB textures, copies, presentation).
    lm.flags = DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine;
    lm.format = t.format;
    lm.dimensions[0] = t.width; lm.dimensions[1] = t.height;
    lm.mipLevels = t.levels;
    dkImageLayoutInitialize(&t.layout, &lm);
    const uint32_t align = dkImageLayoutGetAlignment(&t.layout);
    t.memory = image_heap().alloc(uint32_t(dkImageLayoutGetSize(&t.layout)), align);
    if (!t.memory) { t.levels = 0; return; }
    dkImageInitialize(&t.image, &t.layout, t.memory.block, t.memory.offset);
    write_image_descriptor(t);
}

bool level_ok(const Texture& t, GLint level, int64_t x, int64_t y, int64_t w, int64_t h, const char* what) {
    bool ok = t.levels && level >= 0 && uint32_t(level) < t.levels && x >= 0 && y >= 0 && w > 0 && h > 0;
    if (ok) {
        const int64_t lw = std::max<int64_t>(1, int64_t(t.width) >> level), lh = std::max<int64_t>(1, int64_t(t.height) >> level);
        ok = x + w <= lw && y + h <= lh;
    }
    static unsigned refused = 0;
    if (!ok && refused++ < 16)
        log("dkgl: refused %s: level %d rect %lld,%lld %lldx%lld on %ux%u x%u levels\n", what, level, (long long)x, (long long)y,
            (long long)w, (long long)h, t.width, t.height, t.levels);
    return ok;
}

DkImageView view_of(Texture& t, GLint level) {
    DkImageView v;
    dkImageViewDefaults(&v, &t.image);
    if (level > 0) { v.mipLevelOffset = uint8_t(level); v.mipLevelCount = 1; }
    return v;
}

static void upload_level(Texture& t, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const void* data) {
    if (!data || !level_ok(t, level, x, y, w, h, "texture upload")) return;
    if (type != GL_UNSIGNED_BYTE) { log("dkgl: texture upload type 0x%x unsupported\n", type); return; }
    const uint32_t bpp = format == GL_RGBA ? 4 : format == GL_RG ? 2 : 1;
    const uint32_t bytes = uint32_t(w) * uint32_t(h) * bpp;
    Alloc staging = transient(bytes, 256);
    if (!staging) return;
    std::memcpy(staging.cpu, data, bytes);
    DkImageView v = view_of(t, level);
    DkCopyBuf src = {staging.gpu, 0, 0};
    DkImageRect r = {uint32_t(x), uint32_t(y), 0, uint32_t(w), uint32_t(h), 1};
    dkCmdBufCopyBufferToImage(cmd(), &src, &v, &r, 0);
    dkCmdBufBarrier(cmd(), DkBarrier_Primitives, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
}

} // namespace dkgl

using namespace dkgl;

extern "C" {

// ---------- names ----------
#define DKGL_GEN(fn, map, Type)                                                                    \
    void fn(GLsizei n, GLuint* names) {                                                            \
        for (GLsizei i = 0; i < n; ++i) { names[i] = ctx().new_name(); ctx().map[names[i]] = std::make_unique<Type>(); } \
    }
DKGL_GEN(glGenBuffers, buffers, Buffer)
DKGL_GEN(glGenFramebuffers, framebuffers, Framebuffer)
DKGL_GEN(glGenVertexArrays, vertex_arrays, VertexArray)
DKGL_GEN(glGenSamplers, samplers, Sampler)
void glGenTextures(GLsizei n, GLuint* names) {
    for (GLsizei i = 0; i < n; ++i) {
        names[i] = ctx().new_name();
        auto t = std::make_unique<Texture>();
        t->name = names[i];
        ctx().textures[names[i]] = std::move(t);
    }
}

void glDeleteBuffers(GLsizei n, const GLuint* names) {
    auto& c = ctx();
    for (GLsizei i = 0; i < n; ++i) {
        auto it = c.buffers.find(names[i]);
        if (it == c.buffers.end()) continue;
        release_later(buffer_heap(), it->second->memory);
        if (c.array_buffer == names[i]) c.array_buffer = 0;
        if (c.pack_buffer == names[i]) c.pack_buffer = 0;
        c.buffers.erase(it);
    }
}
void glDeleteTextures(GLsizei n, const GLuint* names) {
    auto& c = ctx();
    for (GLsizei i = 0; i < n; ++i) {
        auto it = c.textures.find(names[i]);
        if (it == c.textures.end()) continue;
        destroy_texture_storage(*it->second);
        for (auto& u : c.texture_units) if (u == names[i]) u = 0;
        c.textures.erase(it);
    }
    mark_draw_target_dirty();
}
void glDeleteFramebuffers(GLsizei n, const GLuint* names) {
    auto& c = ctx();
    for (GLsizei i = 0; i < n; ++i) {
        c.framebuffers.erase(names[i]);
        if (c.draw_fb == names[i]) c.draw_fb = 0;
        if (c.read_fb == names[i]) c.read_fb = 0;
    }
    mark_draw_target_dirty();
}
void glDeleteVertexArrays(GLsizei n, const GLuint* names) {
    for (GLsizei i = 0; i < n; ++i) { ctx().vertex_arrays.erase(names[i]); if (ctx().vertex_array == names[i]) ctx().vertex_array = 0; }
}
void glDeleteSamplers(GLsizei n, const GLuint* names) {
    for (GLsizei i = 0; i < n; ++i) { ctx().samplers.erase(names[i]); for (auto& s : ctx().sampler_units) if (s == names[i]) s = 0; }
}

// ---------- buffers ----------
void glBindBuffer(GLenum target, GLuint name) {
    auto& c = ctx();
    if (name && !c.buffers.count(name)) c.buffers[name] = std::make_unique<Buffer>();
    switch (target) {
    case GL_ARRAY_BUFFER: c.array_buffer = name; break;
    case GL_ELEMENT_ARRAY_BUFFER: c.vao().element_buffer = name; break;
    case GL_PIXEL_PACK_BUFFER: c.pack_buffer = name; break;
    case GL_PIXEL_UNPACK_BUFFER: c.unpack_buffer = name; break;
    case GL_COPY_READ_BUFFER: c.copy_read_buffer = name; break;
    case GL_COPY_WRITE_BUFFER: c.copy_write_buffer = name; break;
    case GL_UNIFORM_BUFFER: c.uniform_buffer = name; break;
    case GL_SHADER_STORAGE_BUFFER: c.storage_buffer = name; break;
    default: break;
    }
}
static GLuint bound_buffer(GLenum target) {
    auto& c = ctx();
    switch (target) {
    case GL_ARRAY_BUFFER: return c.array_buffer;
    case GL_ELEMENT_ARRAY_BUFFER: return c.vao().element_buffer;
    case GL_PIXEL_PACK_BUFFER: return c.pack_buffer;
    case GL_PIXEL_UNPACK_BUFFER: return c.unpack_buffer;
    case GL_COPY_READ_BUFFER: return c.copy_read_buffer;
    case GL_COPY_WRITE_BUFFER: return c.copy_write_buffer;
    case GL_UNIFORM_BUFFER: return c.uniform_buffer;
    case GL_SHADER_STORAGE_BUFFER: return c.storage_buffer;
    default: return 0;
    }
}
void glBufferData(GLenum target, GLsizeiptr size, const void* data, GLenum) {
    Buffer* b = buffer(bound_buffer(target));
    if (!b) return;
    // Orphaning: the old storage stays valid for submitted draws until the GPU passed them.
    release_later(buffer_heap(), b->memory);
    b->memory = size > 0 ? buffer_heap().alloc(uint32_t(size), 256) : Alloc{};
    b->size = uint32_t(size);
    if (data && b->memory) std::memcpy(b->memory.cpu, data, size_t(size));
}
void glBindBufferBase(GLenum target, GLuint index, GLuint name) {
    glBindBuffer(target, name);
    if (target == GL_UNIFORM_BUFFER && index < 16) ctx().uniform_ranges[index] = {name, 0, 0};
}
void glBindBufferRange(GLenum target, GLuint index, GLuint name, GLintptr offset, GLsizeiptr size) {
    glBindBuffer(target, name);
    if (target == GL_UNIFORM_BUFFER && index < 16) ctx().uniform_ranges[index] = {name, offset, size};
}
void* glMapBufferRange(GLenum target, GLintptr offset, GLsizeiptr, GLbitfield access) {
    Buffer* b = buffer(bound_buffer(target));
    if (!b || !b->memory) return nullptr;
    // Reads see GPU writes (glReadPixels into a pack buffer) once their submission completed.
    if ((access & GL_MAP_READ_BIT) && b->last_gpu_write) wait(b->last_gpu_write);
    return static_cast<uint8_t*>(b->memory.cpu) + offset;
}
GLboolean glUnmapBuffer(GLenum) { return GL_TRUE; }
void glMemoryBarrier(GLbitfield) { dkCmdBufBarrier(cmd(), DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache); }

// ---------- textures ----------
void glActiveTexture(GLenum unit) { ctx().active_texture = unit - GL_TEXTURE0; }
void glBindTexture(GLenum, GLuint name) {
    auto& c = ctx();
    if (name && !c.textures.count(name)) { auto t = std::make_unique<Texture>(); t->name = name; c.textures[name] = std::move(t); }
    if (c.active_texture < c.texture_units.size()) c.texture_units[c.active_texture] = name;
}
static Texture* bound_texture() {
    auto& c = ctx();
    return c.active_texture < c.texture_units.size() ? texture(c.texture_units[c.active_texture]) : nullptr;
}
void glTexStorage2D(GLenum, GLsizei levels, GLenum internal, GLsizei w, GLsizei h) {
    if (Texture* t = bound_texture()) create_texture_storage(*t, internal, uint32_t(w), uint32_t(h), uint32_t(levels));
    mark_draw_target_dirty();
}
void glTexImage2D(GLenum, GLint level, GLint internal, GLsizei w, GLsizei h, GLint, GLenum format, GLenum type, const void* data) {
    Texture* t = bound_texture();
    if (!t) return;
    if (level == 0) {
        // A level-0 definition (re)creates the image with the full chain the later levels need.
        uint32_t levels = 1;
        for (uint32_t s = uint32_t(std::max(w, h)); s > 1; s >>= 1) ++levels;
        if (!t->levels || t->width != uint32_t(w) || t->height != uint32_t(h) || t->internal != GLenum(internal) || t->levels != levels)
            create_texture_storage(*t, GLenum(internal), uint32_t(w), uint32_t(h), levels);
        mark_draw_target_dirty();
    }
    if (uint32_t(level) < t->levels) upload_level(*t, level, 0, 0, w, h, format, type, data);
}
void glTexSubImage2D(GLenum, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const void* data) {
    if (Texture* t = bound_texture()) upload_level(*t, level, x, y, w, h, format, type, data);
}
static void texture_parameter(Texture& t, GLenum p, float v) {
    const GLint i = GLint(v);
    switch (p) {
    case GL_TEXTURE_MIN_FILTER: t.min_filter = i; break;
    case GL_TEXTURE_MAG_FILTER: t.mag_filter = i; break;
    case GL_TEXTURE_WRAP_S: t.wrap_s = i; break;
    case GL_TEXTURE_WRAP_T: t.wrap_t = i; break;
    case GL_TEXTURE_BASE_LEVEL: t.base_level = i; break;
    case GL_TEXTURE_MAX_LEVEL: t.max_level = i; break;
    case GL_TEXTURE_MIN_LOD: t.min_lod = v; break;
    case GL_TEXTURE_MAX_LOD: t.max_lod = v; break;
    case 0x84FE: t.anisotropy = v; break; // GL_TEXTURE_MAX_ANISOTROPY_EXT
    default: break;
    }
}
void glTexParameteri(GLenum, GLenum p, GLint v) { if (Texture* t = bound_texture()) texture_parameter(*t, p, float(v)); }
void glTexParameterf(GLenum, GLenum p, GLfloat v) { if (Texture* t = bound_texture()) texture_parameter(*t, p, v); }
void glGetTexParameteriv(GLenum, GLenum p, GLint* out) {
    Texture* t = bound_texture();
    if (!t || !out) return;
    switch (p) {
    case GL_TEXTURE_MIN_FILTER: *out = t->min_filter; break;
    case GL_TEXTURE_MAG_FILTER: *out = t->mag_filter; break;
    case GL_TEXTURE_WRAP_S: *out = t->wrap_s; break;
    case GL_TEXTURE_WRAP_T: *out = t->wrap_t; break;
    case GL_TEXTURE_MAX_LEVEL: *out = t->max_level; break;
    default: *out = 0;
    }
}
void glGenerateMipmap(GLenum) {
    Texture* t = bound_texture();
    if (!t || t->levels < 2) return;
    for (uint32_t l = 1; l < t->levels; ++l) {
        DkImageView src = view_of(*t, GLint(l - 1)), dst = view_of(*t, GLint(l));
        DkImageRect s = {0, 0, 0, std::max(1u, t->width >> (l - 1)), std::max(1u, t->height >> (l - 1)), 1};
        DkImageRect d = {0, 0, 0, std::max(1u, t->width >> l), std::max(1u, t->height >> l), 1};
        dkCmdBufBlitImage(cmd(), &src, &s, &dst, &d, DkBlitFlag_FilterLinear, 0);
    }
    dkCmdBufBarrier(cmd(), DkBarrier_Primitives, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
}

// ---------- samplers ----------
void glBindSampler(GLuint unit, GLuint name) {
    auto& c = ctx();
    if (name && !c.samplers.count(name)) c.samplers[name] = std::make_unique<Sampler>();
    if (unit < c.sampler_units.size()) c.sampler_units[unit] = name;
}
static void sampler_parameter(Sampler& s, GLenum p, float v) {
    const GLint i = GLint(v);
    switch (p) {
    case GL_TEXTURE_MIN_FILTER: s.min_filter = i; break;
    case GL_TEXTURE_MAG_FILTER: s.mag_filter = i; break;
    case GL_TEXTURE_WRAP_S: s.wrap_s = i; break;
    case GL_TEXTURE_WRAP_T: s.wrap_t = i; break;
    case GL_TEXTURE_MIN_LOD: s.min_lod = v; break;
    case GL_TEXTURE_MAX_LOD: s.max_lod = v; break;
    case 0x84FE: s.anisotropy = v; break;
    default: break;
    }
}
void glSamplerParameteri(GLuint name, GLenum p, GLint v) { auto it = ctx().samplers.find(name); if (it != ctx().samplers.end()) sampler_parameter(*it->second, p, float(v)); }
void glSamplerParameterf(GLuint name, GLenum p, GLfloat v) { auto it = ctx().samplers.find(name); if (it != ctx().samplers.end()) sampler_parameter(*it->second, p, v); }

// ---------- framebuffers ----------
void glBindFramebuffer(GLenum target, GLuint name) {
    auto& c = ctx();
    if (name && !c.framebuffers.count(name)) c.framebuffers[name] = std::make_unique<Framebuffer>();
    if (target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER) c.draw_fb = name;
    if (target == GL_FRAMEBUFFER || target == GL_READ_FRAMEBUFFER) c.read_fb = name;
}
void glFramebufferTexture2D(GLenum target, GLenum attachment, GLenum, GLuint tex, GLint level) {
    auto& c = ctx();
    Framebuffer* f = framebuffer(target == GL_READ_FRAMEBUFFER ? c.read_fb : c.draw_fb);
    if (!f) return;
    if (attachment == GL_COLOR_ATTACHMENT0) f->color = {tex, level};
    else if (attachment == GL_DEPTH_ATTACHMENT || attachment == GL_DEPTH_STENCIL_ATTACHMENT) f->depth = {tex, level};
    ++f->generation;
    mark_draw_target_dirty();
}
GLenum glCheckFramebufferStatus(GLenum) { return GL_FRAMEBUFFER_COMPLETE; }
void glDrawBuffers(GLsizei, const GLenum*) {}
void glInvalidateFramebuffer(GLenum, GLsizei, const GLenum*) {}

// ---------- vertex arrays ----------
void glBindVertexArray(GLuint name) {
    auto& c = ctx();
    if (name && !c.vertex_arrays.count(name)) c.vertex_arrays[name] = std::make_unique<VertexArray>();
    c.vertex_array = name;
}
void glEnableVertexAttribArray(GLuint i) { if (i < 16) ctx().vao().attribs[i].enabled = true; }
void glDisableVertexAttribArray(GLuint i) { if (i < 16) ctx().vao().attribs[i].enabled = false; }
static void attrib_pointer(GLuint i, GLint size, GLenum type, bool normalized, bool integer, GLsizei stride, const void* pointer) {
    if (i >= 16) return;
    auto& v = ctx().vao();
    auto& a = v.attribs[i];
    a.size = size; a.type = type; a.normalized = normalized; a.integer = integer; a.relative_offset = 0; a.binding = i;
    auto& b = v.bindings[i];
    b.buffer = ctx().array_buffer;
    b.offset = reinterpret_cast<GLintptr>(pointer);
    if (!stride) {
        const GLsizei bytes = (type == GL_FLOAT || type == GL_INT || type == GL_UNSIGNED_INT) ? 4 : (type == GL_SHORT || type == GL_UNSIGNED_SHORT) ? 2 : 1;
        stride = bytes * size;
    }
    b.stride = stride;
}
void glVertexAttribPointer(GLuint i, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer) {
    attrib_pointer(i, size, type, normalized, false, stride, pointer);
}
void glVertexAttribIPointer(GLuint i, GLint size, GLenum type, GLsizei stride, const void* pointer) {
    attrib_pointer(i, size, type, false, true, stride, pointer);
}
void glVertexAttribFormat(GLuint i, GLint size, GLenum type, GLboolean normalized, GLuint offset) {
    if (i >= 16) return;
    auto& a = ctx().vao().attribs[i];
    a.size = size; a.type = type; a.normalized = normalized; a.integer = false; a.relative_offset = offset;
}
void glVertexAttribIFormat(GLuint i, GLint size, GLenum type, GLuint offset) {
    if (i >= 16) return;
    auto& a = ctx().vao().attribs[i];
    a.size = size; a.type = type; a.normalized = false; a.integer = true; a.relative_offset = offset;
}
void glVertexAttribBinding(GLuint i, GLuint binding) { if (i < 16) ctx().vao().attribs[i].binding = binding; }
void glBindVertexBuffer(GLuint binding, GLuint name, GLintptr offset, GLsizei stride) {
    if (binding >= 16) return;
    auto& b = ctx().vao().bindings[binding];
    b.buffer = name; b.offset = offset; b.stride = stride;
}
void glVertexAttrib4f(GLuint i, GLfloat x, GLfloat y, GLfloat z, GLfloat w) {
    if (i >= 16) return;
    auto& g = ctx().generic[i];
    g.integer = false; g.f[0] = x; g.f[1] = y; g.f[2] = z; g.f[3] = w;
}
void glVertexAttribI4ui(GLuint i, GLuint x, GLuint y, GLuint z, GLuint w) {
    if (i >= 16) return;
    auto& g = ctx().generic[i];
    g.integer = true; g.u[0] = x; g.u[1] = y; g.u[2] = z; g.u[3] = w;
}

// ---------- sync ----------
GLsync glFenceSync(GLenum, GLbitfield) {
    auto& c = ctx();
    const uintptr_t id = c.next_sync++;
    auto s = std::make_unique<Sync>();
    s->seq = flush();
    c.syncs[id] = std::move(s);
    return reinterpret_cast<GLsync>(id);
}
GLenum glClientWaitSync(GLsync sync, GLbitfield, GLuint64 timeout) {
    auto it = ctx().syncs.find(reinterpret_cast<uintptr_t>(sync));
    if (it == ctx().syncs.end()) return GL_WAIT_FAILED;
    const uint64_t seq = it->second->seq;
    if (done(seq)) return GL_ALREADY_SIGNALED;
    if (!timeout) return GL_TIMEOUT_EXPIRED;
    wait(seq);
    return GL_CONDITION_SATISFIED;
}
void glDeleteSync(GLsync sync) { ctx().syncs.erase(reinterpret_cast<uintptr_t>(sync)); }
void glFinish() { finish(); }
void glFlush() { flush(); }

// ---------- capabilities and queries ----------
static bool* capability(GLenum cap) {
    auto& c = ctx();
    switch (cap) {
    case GL_BLEND: return &c.blend;
    case GL_DEPTH_TEST: return &c.depth_test;
    case GL_CULL_FACE: return &c.cull;
    case GL_SCISSOR_TEST: return &c.scissor_test;
    default: return nullptr;
    }
}
void glEnable(GLenum cap) { if (bool* b = capability(cap)) { *b = true; ctx().state_dirty = true; } }
void glDisable(GLenum cap) { if (bool* b = capability(cap)) { *b = false; ctx().state_dirty = true; } }
GLboolean glIsEnabled(GLenum cap) { bool* b = capability(cap); return b && *b; }
GLenum glGetError() { auto& c = ctx(); const GLenum e = c.error; c.error = GL_NO_ERROR; return e; }
void glPixelStorei(GLenum p, GLint v) { if (p == GL_PACK_ALIGNMENT) ctx().pack_alignment = v; }

const GLubyte* glGetString(GLenum name) {
    switch (name) {
    case GL_VENDOR: return reinterpret_cast<const GLubyte*>("dkgl");
    case GL_RENDERER: return reinterpret_cast<const GLubyte*>("dkgl (deko3d, NVIDIA Tegra X1)");
    case GL_VERSION: return reinterpret_cast<const GLubyte*>("OpenGL ES 3.1 dkgl");
    case GL_SHADING_LANGUAGE_VERSION: return reinterpret_cast<const GLubyte*>("OpenGL ES GLSL ES 3.10");
    case GL_EXTENSIONS: return reinterpret_cast<const GLubyte*>("GL_EXT_texture_filter_anisotropic");
    default: return nullptr;
    }
}
const GLubyte* glGetStringi(GLenum name, GLuint i) {
    if (name == GL_EXTENSIONS && i == 0) return reinterpret_cast<const GLubyte*>("GL_EXT_texture_filter_anisotropic");
    return nullptr;
}
void glGetIntegerv(GLenum p, GLint* out) {
    if (!out) return;
    auto& c = ctx();
    switch (p) {
    case GL_MAJOR_VERSION: *out = 3; break;
    case GL_MINOR_VERSION: *out = 1; break;
    case GL_MAX_VERTEX_ATTRIBS: *out = 16; break;
    case GL_MAX_UNIFORM_BLOCK_SIZE: *out = DK_UNIFORM_BUF_MAX_SIZE; break;
    case GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT: *out = DK_UNIFORM_BUF_ALIGNMENT; break;
    case GL_NUM_EXTENSIONS: *out = 1; break;
    case GL_NUM_PROGRAM_BINARY_FORMATS: *out = 0; break;
    case GL_MAX_TEXTURE_SIZE: *out = 16384; break;
    case GL_MAX_VIEWPORT_DIMS: out[0] = out[1] = 16384; break;
    case GL_VIEWPORT: for (int i = 0; i < 4; ++i) out[i] = c.viewport[i]; break;
    case GL_SCISSOR_BOX: for (int i = 0; i < 4; ++i) out[i] = c.scissor[i]; break;
    case GL_CURRENT_PROGRAM: *out = GLint(c.current_program); break;
    case GL_VERTEX_ARRAY_BINDING: *out = GLint(c.vertex_array); break;
    case GL_ARRAY_BUFFER_BINDING: *out = GLint(c.array_buffer); break;
    case GL_ELEMENT_ARRAY_BUFFER_BINDING: *out = GLint(c.vao().element_buffer); break;
    case GL_PIXEL_PACK_BUFFER_BINDING: *out = GLint(c.pack_buffer); break;
    case GL_ACTIVE_TEXTURE: *out = GLint(GL_TEXTURE0 + c.active_texture); break;
    case GL_TEXTURE_BINDING_2D: *out = GLint(c.texture_units[c.active_texture]); break;
    case GL_SAMPLER_BINDING: *out = GLint(c.sampler_units[c.active_texture]); break;
    case GL_DRAW_FRAMEBUFFER_BINDING: *out = GLint(c.draw_fb); break;
    case GL_READ_FRAMEBUFFER_BINDING: *out = GLint(c.read_fb); break;
    case GL_BLEND_SRC_RGB: *out = GLint(c.blend_src_rgb); break;
    case GL_BLEND_DST_RGB: *out = GLint(c.blend_dst_rgb); break;
    case GL_BLEND_SRC_ALPHA: *out = GLint(c.blend_src_a); break;
    case GL_BLEND_DST_ALPHA: *out = GLint(c.blend_dst_a); break;
    case GL_BLEND_EQUATION_RGB: *out = GLint(c.blend_eq_rgb); break;
    case GL_BLEND_EQUATION_ALPHA: *out = GLint(c.blend_eq_a); break;
    case GL_DEPTH_FUNC: *out = GLint(c.depth_func); break;
    case GL_PACK_ALIGNMENT: *out = c.pack_alignment; break;
    default: *out = 0; log("dkgl: glGetIntegerv 0x%x not tracked\n", p); break;
    }
}
void glGetFloatv(GLenum p, GLfloat* out) {
    if (!out) return;
    if (p == 0x84FF) { *out = 16.0f; return; } // GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
    GLint v = 0; glGetIntegerv(p, &v); *out = float(v);
}
void glGetBooleanv(GLenum p, GLboolean* out) {
    if (!out) return;
    auto& c = ctx();
    switch (p) {
    case GL_DEPTH_WRITEMASK: *out = c.depth_mask ? GL_TRUE : GL_FALSE; break;
    case GL_COLOR_WRITEMASK:
        for (int i = 0; i < 4; ++i) out[i] = c.color_mask[i] ? GL_TRUE : GL_FALSE;
        break;
    case GL_BLEND: *out = c.blend ? GL_TRUE : GL_FALSE; break;
    case GL_DEPTH_TEST: *out = c.depth_test ? GL_TRUE : GL_FALSE; break;
    case GL_CULL_FACE: *out = c.cull ? GL_TRUE : GL_FALSE; break;
    case GL_SCISSOR_TEST: *out = c.scissor_test ? GL_TRUE : GL_FALSE; break;
    default: *out = GL_FALSE; break;
    }
}
} // extern "C"
