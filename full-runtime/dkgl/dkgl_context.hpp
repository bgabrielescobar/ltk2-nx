// dkgl GL state (one context).
#pragma once
#include "dkgl_internal.hpp"

namespace dkgl {

struct Context {
    // Objects by name (0 is never stored; VAO 0 is default_vao).
    std::unordered_map<GLuint, std::unique_ptr<Texture>> textures;
    std::unordered_map<GLuint, std::unique_ptr<Buffer>> buffers;
    std::unordered_map<GLuint, std::unique_ptr<Framebuffer>> framebuffers;
    std::unordered_map<GLuint, std::unique_ptr<VertexArray>> vertex_arrays;
    std::unordered_map<GLuint, std::unique_ptr<Sampler>> samplers;
    std::unordered_map<GLuint, std::unique_ptr<ShaderObject>> shaders;
    std::unordered_map<GLuint, std::unique_ptr<Program>> programs;
    std::unordered_map<uintptr_t, std::unique_ptr<Sync>> syncs;
    GLuint next_name = 1;
    uintptr_t next_sync = 1;
    VertexArray default_vao;

    // Bindings.
    GLuint array_buffer = 0, pack_buffer = 0, unpack_buffer = 0, copy_read_buffer = 0, copy_write_buffer = 0,
           uniform_buffer = 0, storage_buffer = 0;
    struct Range { GLuint buffer = 0; GLintptr offset = 0; GLsizeiptr size = 0; };
    std::array<Range, 16> uniform_ranges{};
    GLuint vertex_array = 0;
    GLuint draw_fb = 0, read_fb = 0;
    GLuint current_program = 0;
    GLenum active_texture = 0; // unit index
    std::array<GLuint, 32> texture_units{};
    std::array<GLuint, 32> sampler_units{};

    // Fixed-function state.
    bool blend = false, depth_test = false, cull = false, scissor_test = false;
    GLenum blend_src_rgb = GL_ONE, blend_dst_rgb = GL_ZERO, blend_src_a = GL_ONE, blend_dst_a = GL_ZERO;
    GLenum blend_eq_rgb = GL_FUNC_ADD, blend_eq_a = GL_FUNC_ADD;
    GLenum depth_func = GL_LESS; bool depth_mask = true;
    GLenum cull_face = GL_BACK, front_face = GL_CCW;
    std::array<bool, 4> color_mask{{true, true, true, true}};
    GLint viewport[4] = {0, 0, 0, 0};
    GLint scissor[4] = {0, 0, 0, 0};
    float depth_near = 0, depth_far = 1;
    float clear_color[4] = {0, 0, 0, 0};
    float clear_depth = 1;
    // Generic attribute values for disabled arrays.
    struct Generic { bool integer = false; float f[4] = {0, 0, 0, 1}; uint32_t u[4] = {0, 0, 0, 1}; };
    std::array<Generic, 16> generic{};

    // Default framebuffer (private image, blitted into the swapchain on swap).
    std::unique_ptr<Texture> back_color, back_depth;
    uint32_t back_width = 0, back_height = 0;

    // Emission caches.
    uint32_t bound_target_generation = ~0u;
    GLuint bound_target_fb = ~0u;
    bool state_dirty = true;
    GLenum error = GL_NO_ERROR;
    int pack_alignment = 4;

    VertexArray& vao() {
        if (!vertex_array) return default_vao;
        auto it = vertex_arrays.find(vertex_array);
        return it == vertex_arrays.end() ? default_vao : *it->second;
    }
    GLuint new_name() { return next_name++; }
    void set_error(GLenum e) { if (error == GL_NO_ERROR) error = e; }
};

} // namespace dkgl
