// dkgl: the subset of GLES 3.1 + EGL 1.5 the Switch build uses, implemented on deko3d.
// See docs/DEKO3D.md. Single GL thread (the renderer's); no shared contexts.
//
// Conventions:
// - deko3d's default upper-left origin with GL's memory layout: row 0 of every image is GL's
//   bottom row, so viewports, scissors, gl_FragCoord, texture coordinates and glReadPixels use the
//   same numbers as GL. Only the visual vertical axis flips, so the front face is inverted and the
//   default framebuffer is a private image blitted with FlipY into the swapchain on eglSwapBuffers.
// - DkDeviceFlags_DepthMinusOneToOne: GL clip-space depth.
// - Shaders are precompiled on the PC (scripts/deko3d_shaders.py): <dir>/<stage>-<fnv1a64>.dksh +
//   .refl. Loose uniforms live in std140 blocks (binding 4 fragment, 5 vertex) emulated here.
#pragma once
#include <deko3d.h>
#include <EGL/egl.h>
#include <GLES3/gl32.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace dkgl {

void log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
// Last operations (dumped to the log when the GPU queue faults).
void trace(const char* what, int64_t a = 0, int64_t b = 0, int64_t c = 0, int64_t d = 0);

// ---------- memory ----------
struct Alloc {
    DkMemBlock block = nullptr;
    uint32_t offset = 0, size = 0;
    void* cpu = nullptr;
    DkGpuAddr gpu = DK_GPU_ADDR_INVALID;
    explicit operator bool() const { return block != nullptr; }
};
// First-fit suballocator over memblocks of one kind.
class Heap {
public:
    Heap(uint32_t flags, uint32_t block_size) : flags_(flags), block_size_(block_size) {}
    Alloc alloc(uint32_t size, uint32_t align);
    void free(const Alloc&);
    void destroy_all();
    std::size_t blocks() const { return blocks_.size(); }
private:
    struct Block { DkMemBlock mem; uint32_t size; std::map<uint32_t, uint32_t> free; };
    uint32_t flags_, block_size_;
    std::vector<Block> blocks_;
};
// Frees an allocation once the GPU passed the submission that last used it.
void release_later(Heap&, const Alloc&);
// Per-submission linear upload memory (uniform blocks, staging, constant attributes).
Alloc transient(uint32_t size, uint32_t align);

// ---------- submission ----------
DkCmdBuf cmd();
uint64_t recording_seq();             // submission the commands recorded now belong to
uint64_t flush();                     // submits; returns the flushed submission
extern uint64_t bind_epoch;           // bumped at each submission: cached GPU bindings are re-emitted
void wait(uint64_t seq);              // waits for a flushed submission
bool done(uint64_t seq);
void finish();                        // flush + wait idle

// ---------- objects ----------
struct Texture {
    GLuint name = 0;
    DkImage image{};
    DkImageLayout layout{};
    Alloc memory;
    DkImageFormat format = DkImageFormat_None;
    GLenum internal = 0;
    uint32_t width = 0, height = 0, levels = 0;
    bool depth = false;
    uint32_t descriptor = 0; // image descriptor slot
    // Texture parameters (used when no sampler object is bound to the unit).
    GLint min_filter = GL_NEAREST_MIPMAP_LINEAR, mag_filter = GL_LINEAR, wrap_s = GL_REPEAT, wrap_t = GL_REPEAT;
    GLint base_level = 0, max_level = 1000;
    float min_lod = -1000, max_lod = 1000, lod_bias = 0, anisotropy = 1;
    uint64_t last_write = 0; // submission of the last render/copy into it
};
struct Sampler {
    GLint min_filter = GL_NEAREST_MIPMAP_LINEAR, mag_filter = GL_LINEAR, wrap_s = GL_REPEAT, wrap_t = GL_REPEAT;
    float min_lod = -1000, max_lod = 1000, lod_bias = 0, anisotropy = 1;
};
struct Buffer {
    Alloc memory;
    uint32_t size = 0;
    uint64_t last_gpu_write = 0;
};
struct Attachment { GLuint texture = 0; GLint level = 0; };
struct Framebuffer {
    Attachment color, depth;
    uint32_t generation = 0;
};
struct VertexAttrib {
    bool enabled = false, normalized = false, integer = false;
    GLint size = 4; GLenum type = GL_FLOAT;
    GLuint relative_offset = 0, binding = 0;
};
struct VertexBinding { GLuint buffer = 0; GLintptr offset = 0; GLsizei stride = 0; GLuint divisor = 0; };
struct VertexArray {
    std::array<VertexAttrib, 16> attribs{};
    std::array<VertexBinding, 16> bindings{};
    GLuint element_buffer = 0;
    VertexArray() { for (unsigned i = 0; i < 16; ++i) attribs[i].binding = i; }
};
struct ShaderObject { GLenum type = 0; std::string source; };
struct UniformInfo {
    std::string name;
    int stage = 0;          // 0 vertex block, 1 fragment block, 2 sampler
    uint32_t offset = 0, count = 1, stride = 0;
    std::string type;
    int binding = -1;       // samplers
    int other = -1;         // same name in the other stage's block
};
struct LoadedShader {
    DkShader shader{};
    Alloc code;
    // Reflection (.refl).
    int block_binding = -1;
    uint32_t block_size = 0;
    struct U { std::string name, type; uint32_t offset, count, stride; };
    std::vector<U> uniforms;
    std::vector<std::pair<std::string, int>> samplers, blocks;
    std::vector<std::pair<int, std::string>> attributes;
};
struct Program {
    std::vector<GLuint> shaders;
    bool linked = false;
    std::string log;
    LoadedShader* vertex = nullptr;
    LoadedShader* fragment = nullptr;
    std::vector<UniformInfo> uniforms;
    std::vector<uint8_t> vertex_data, fragment_data; // loose uniform blocks (CPU copies)
    bool vertex_dirty = true, fragment_dirty = true;
    std::array<int, 32> sampler_unit{}; // fragment sampler binding -> texture unit
    std::vector<std::pair<std::string, int>> blocks; // named uniform blocks and their bindings
    // Loose blocks uploaded for this submission (transient memory lives for one submission).
    uint64_t upload_seq = 0;
    DkGpuAddr vertex_addr = 0, fragment_addr = 0;
};
struct Sync { uint64_t seq = 0; };

struct Context;
Context& ctx();

Texture* texture(GLuint);
Buffer* buffer(GLuint);
Framebuffer* framebuffer(GLuint);
Program* program(GLuint);

// Image descriptor table / sampler descriptor cache.
uint32_t new_image_descriptor();
void write_image_descriptor(Texture&);
uint32_t sampler_descriptor(const DkSampler&);
void bind_descriptor_sets();

// Pack of precompiled shaders.
LoadedShader* load_shader(GLenum type, const std::string& source, std::string& error);
uint64_t fnv1a64(const std::string&);

DkImageView view_of(Texture&, GLint level = 0);
// Whether level exists and the rectangle fits in it; deko3d aborts the program otherwise (Mesa
// ignores such calls). The first refusals are logged.
bool level_ok(const Texture&, GLint level, int64_t x = 0, int64_t y = 0, int64_t w = 1, int64_t h = 1, const char* what = "");
void mark_draw_target_dirty();
Texture* default_color();
Texture* default_depth();
Heap& image_heap();
Heap& buffer_heap();
void destroy_dummy_texture();
void destroy_loaded_shaders();

} // namespace dkgl
