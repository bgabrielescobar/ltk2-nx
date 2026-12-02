// dkgl drawing: fixed-function state, render targets, vertex input, textures, uniforms, draws,
// clears, blits, copies and readback.
#include "dkgl_context.hpp"

#include <algorithm>
#include <cstring>

namespace dkgl {
Heap& buffer_heap();
void create_texture_storage(Texture& t, GLenum internal, uint32_t w, uint32_t h, uint32_t levels);

namespace {
DkCompareOp compare(GLenum f) {
    switch (f) {
    case GL_NEVER: return DkCompareOp_Never; case GL_LESS: return DkCompareOp_Less; case GL_EQUAL: return DkCompareOp_Equal;
    case GL_LEQUAL: return DkCompareOp_Lequal; case GL_GREATER: return DkCompareOp_Greater; case GL_NOTEQUAL: return DkCompareOp_NotEqual;
    case GL_GEQUAL: return DkCompareOp_Gequal; default: return DkCompareOp_Always;
    }
}
DkBlendFactor factor(GLenum f) {
    switch (f) {
    case GL_ZERO: return DkBlendFactor_Zero; case GL_ONE: return DkBlendFactor_One;
    case GL_SRC_COLOR: return DkBlendFactor_SrcColor; case GL_ONE_MINUS_SRC_COLOR: return DkBlendFactor_InvSrcColor;
    case GL_SRC_ALPHA: return DkBlendFactor_SrcAlpha; case GL_ONE_MINUS_SRC_ALPHA: return DkBlendFactor_InvSrcAlpha;
    case GL_DST_ALPHA: return DkBlendFactor_DstAlpha; case GL_ONE_MINUS_DST_ALPHA: return DkBlendFactor_InvDstAlpha;
    case GL_DST_COLOR: return DkBlendFactor_DstColor; case GL_ONE_MINUS_DST_COLOR: return DkBlendFactor_InvDstColor;
    case GL_SRC_ALPHA_SATURATE: return DkBlendFactor_SrcAlphaSaturate;
    case GL_CONSTANT_COLOR: return DkBlendFactor_ConstColor; case GL_ONE_MINUS_CONSTANT_COLOR: return DkBlendFactor_InvConstColor;
    case GL_CONSTANT_ALPHA: return DkBlendFactor_ConstAlpha; case GL_ONE_MINUS_CONSTANT_ALPHA: return DkBlendFactor_InvConstAlpha;
    default: return DkBlendFactor_One;
    }
}
DkBlendOp blend_op(GLenum e) {
    switch (e) {
    case GL_FUNC_SUBTRACT: return DkBlendOp_Sub; case GL_FUNC_REVERSE_SUBTRACT: return DkBlendOp_RevSub;
    case GL_MIN: return DkBlendOp_Min; case GL_MAX: return DkBlendOp_Max; default: return DkBlendOp_Add;
    }
}
DkPrimitive primitive(GLenum mode) {
    switch (mode) {
    case GL_POINTS: return DkPrimitive_Points; case GL_LINES: return DkPrimitive_Lines; case GL_LINE_LOOP: return DkPrimitive_LineLoop;
    case GL_LINE_STRIP: return DkPrimitive_LineStrip; case GL_TRIANGLE_STRIP: return DkPrimitive_TriangleStrip;
    case GL_TRIANGLE_FAN: return DkPrimitive_TriangleFan; default: return DkPrimitive_Triangles;
    }
}
DkWrapMode wrap(GLint w) {
    switch (w) {
    case GL_CLAMP_TO_EDGE: return DkWrapMode_ClampToEdge; case GL_MIRRORED_REPEAT: return DkWrapMode_MirroredRepeat;
    default: return DkWrapMode_Repeat;
    }
}
DkSampler make_sampler(GLint minf, GLint magf, GLint ws, GLint wt, float min_lod, float max_lod, float bias, float aniso,
                       GLint base_level, GLint max_level, uint32_t levels) {
    DkSampler s;
    dkSamplerDefaults(&s);
    s.magFilter = magf == GL_LINEAR ? DkFilter_Linear : DkFilter_Nearest;
    switch (minf) {
    case GL_LINEAR: s.minFilter = DkFilter_Linear; s.mipFilter = DkMipFilter_None; break;
    case GL_NEAREST_MIPMAP_NEAREST: s.minFilter = DkFilter_Nearest; s.mipFilter = DkMipFilter_Nearest; break;
    case GL_LINEAR_MIPMAP_NEAREST: s.minFilter = DkFilter_Linear; s.mipFilter = DkMipFilter_Nearest; break;
    case GL_NEAREST_MIPMAP_LINEAR: s.minFilter = DkFilter_Nearest; s.mipFilter = DkMipFilter_Linear; break;
    case GL_LINEAR_MIPMAP_LINEAR: s.minFilter = DkFilter_Linear; s.mipFilter = DkMipFilter_Linear; break;
    default: s.minFilter = DkFilter_Nearest; s.mipFilter = DkMipFilter_None; break;
    }
    s.wrapMode[0] = wrap(ws); s.wrapMode[1] = wrap(wt); s.wrapMode[2] = DkWrapMode_ClampToEdge;
    // GL's level range clamps the LOD as well (base/max level and min/max LOD).
    const float top = float(std::max(0, std::min<GLint>(max_level, GLint(levels ? levels - 1 : 0))));
    s.lodClampMin = std::max(min_lod, float(std::max(0, base_level)));
    s.lodClampMax = std::max(s.lodClampMin, std::min(max_lod, top));
    s.lodBias = bias;
    s.maxAnisotropy = std::max(1.0f, std::min(16.0f, aniso));
    return s;
}

// Last bindings emitted in the current submission (skips identical re-binds; 2026-11-30 console:
// the GL thread was the bottleneck in heavy areas).
struct Bound {
    uint64_t epoch = 0;
    const void* vertex = nullptr; const void* fragment = nullptr; // LoadedShader (stable, from the pack)
    std::array<std::pair<DkGpuAddr, uint32_t>, 16> ubo{};
    std::array<std::array<DkResHandle, 32>, 2> textures{};
    void sync() {
        if (epoch == bind_epoch) return;
        *this = Bound{};
        epoch = bind_epoch;
    }
} bound;

struct Emitted {
    GLint viewport[4] = {-1, -1, -1, -1};
    float near = -1, far = -1;
    GLint scissor[4] = {-1, -1, -1, -1};
    uint32_t target_w = 0, target_h = 0;
} emitted;

// Fixed-function state as plain integers (no padding), compared before re-binding: the renderer
// sets blend/depth/cull and glUseProgram around almost every draw, mostly to the same values.
struct FixedKey {
    uint32_t cull, cull_face, front_face, blend, color_mask, blend_eq_rgb, blend_eq_a,
        blend_src_rgb, blend_dst_rgb, blend_src_a, blend_dst_a, depth_test, depth_mask, depth_func;
    bool operator==(const FixedKey& o) const { return std::memcmp(this, &o, sizeof *this) == 0; }
};
struct EmittedFixed {
    uint64_t epoch = 0;
    FixedKey key{};
} emitted_fixed;

// Last vertex input state bound in the current submission.
struct EmittedVertex {
    uint64_t epoch = 0;
    unsigned count = 0, slots = 0;
    std::array<DkVtxAttribState, 16> attribs{};
    std::array<DkVtxBufferState, 16> states{};
    std::array<DkBufExtents, 16> extents{};
    // Constant (disabled-array) values last uploaded, reused while unchanged.
    std::array<uint8_t, 256> constants{};
    DkGpuAddr constants_gpu = 0;
    // Index buffer.
    DkGpuAddr index_addr = 0;
    uint32_t index_format = ~0u;
    void sync() {
        if (epoch == bind_epoch) return;
        *this = EmittedVertex{};
        epoch = bind_epoch;
    }
} emitted_vertex;

std::unique_ptr<Texture> dummy_tex;
Texture* dummy_texture() {
    if (!dummy_tex) {
        dummy_tex = std::make_unique<Texture>();
        create_texture_storage(*dummy_tex, GL_RGBA8, 1, 1, 1);
        Alloc a = transient(256, 256);
        std::memset(a.cpu, 0, 4);
        DkImageView v = view_of(*dummy_tex);
        DkCopyBuf src = {a.gpu, 0, 0};
        DkImageRect r = {0, 0, 0, 1, 1, 1};
        dkCmdBufCopyBufferToImage(cmd(), &src, &v, &r, 0);
    }
    return dummy_tex.get();
}

void resolve_target(GLuint fb, Texture*& color, GLint& color_level, Texture*& depth) {
    color = nullptr; depth = nullptr; color_level = 0;
    if (!fb) { color = default_color(); depth = default_depth(); return; }
    if (Framebuffer* f = framebuffer(fb)) {
        color = f->color.texture ? texture(f->color.texture) : nullptr;
        color_level = f->color.level;
        depth = f->depth.texture ? texture(f->depth.texture) : nullptr;
    }
}

void bind_target() {
    auto& c = ctx();
    Framebuffer* f = c.draw_fb ? framebuffer(c.draw_fb) : nullptr;
    const uint32_t generation = f ? f->generation : 0;
    if (c.bound_target_fb == c.draw_fb && c.bound_target_generation == generation) return;
    Texture *color, *depth; GLint level;
    resolve_target(c.draw_fb, color, level, depth);
    // Work into the previous target finishes before anything samples it.
    dkCmdBufBarrier(cmd(), DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    DkImageView cv{}, dv{};
    if (color && !level_ok(*color, level, 0, 0, 1, 1, "color target")) color = nullptr;
    if (color) cv = view_of(*color, level);
    if (depth && depth->levels) dv = view_of(*depth);
    const DkImageView* colors[1] = {&cv};
    dkCmdBufBindRenderTargets(cmd(), (color && color->levels) ? colors : nullptr, (color && color->levels) ? 1 : 0,
                              (depth && depth->levels) ? &dv : nullptr);
    emitted.target_w = color ? std::max(1u, color->width >> level) : depth ? depth->width : 1;
    emitted.target_h = color ? std::max(1u, color->height >> level) : depth ? depth->height : 1;
    trace("target", c.draw_fb, color ? color->width : 0, color ? color->height : 0, depth ? int64_t(depth->width) << 16 | depth->height : 0);
    c.bound_target_fb = c.draw_fb;
    c.bound_target_generation = generation;
    emitted.scissor[0] = -1;
    emitted_fixed.epoch = 0; // fixed state re-emitted after a target switch (as before)
    c.state_dirty = true;
}

void emit_viewport_scissor(bool force_full_scissor) {
    auto& c = ctx();
    if (std::memcmp(emitted.viewport, c.viewport, sizeof c.viewport) || emitted.near != c.depth_near || emitted.far != c.depth_far) {
        DkViewport v = {float(c.viewport[0]), float(c.viewport[1]), float(c.viewport[2]), float(c.viewport[3]), c.depth_near, c.depth_far};
        dkCmdBufSetViewports(cmd(), 0, &v, 1);
        std::memcpy(emitted.viewport, c.viewport, sizeof c.viewport);
        emitted.near = c.depth_near; emitted.far = c.depth_far;
    }
    GLint s[4];
    if (c.scissor_test && !force_full_scissor) std::memcpy(s, c.scissor, sizeof s);
    else { s[0] = 0; s[1] = 0; s[2] = GLint(emitted.target_w); s[3] = GLint(emitted.target_h); }
    if (std::memcmp(emitted.scissor, s, sizeof s)) {
        DkScissor d = {uint32_t(std::max(0, s[0])), uint32_t(std::max(0, s[1])), uint32_t(std::max(0, s[2])), uint32_t(std::max(0, s[3]))};
        dkCmdBufSetScissors(cmd(), 0, &d, 1);
        std::memcpy(emitted.scissor, s, sizeof s);
    }
}

void emit_fixed_state() {
    auto& c = ctx();
    if (!c.state_dirty) return;
    c.state_dirty = false;
    const uint32_t mask = (c.color_mask[0] ? DkColorMask_R : 0) | (c.color_mask[1] ? DkColorMask_G : 0) |
                          (c.color_mask[2] ? DkColorMask_B : 0) | (c.color_mask[3] ? DkColorMask_A : 0);
    const FixedKey k = {uint32_t(c.cull), c.cull_face, c.front_face, uint32_t(c.blend), mask, c.blend_eq_rgb, c.blend_eq_a,
                        c.blend_src_rgb, c.blend_dst_rgb, c.blend_src_a, c.blend_dst_a, uint32_t(c.depth_test),
                        uint32_t(c.depth_mask), c.depth_func};
    if (emitted_fixed.epoch == bind_epoch && emitted_fixed.key == k) return;
    emitted_fixed.epoch = bind_epoch;
    emitted_fixed.key = k;
    DkRasterizerState rs;
    dkRasterizerStateDefaults(&rs);
    rs.cullMode = !c.cull ? DkFace_None : c.cull_face == GL_FRONT ? DkFace_Front : c.cull_face == GL_BACK ? DkFace_Back : DkFace_FrontAndBack;
    // Lower-left origin: GL's winding as is (the upper-left attempt culled floors and faces).
    rs.frontFace = c.front_face == GL_CCW ? DkFrontFace_CCW : DkFrontFace_CW;
    dkCmdBufBindRasterizerState(cmd(), &rs);
    DkColorState cs;
    dkColorStateDefaults(&cs);
    dkColorStateSetBlendEnable(&cs, 0, c.blend);
    dkCmdBufBindColorState(cmd(), &cs);
    DkColorWriteState cw;
    dkColorWriteStateDefaults(&cw);
    dkColorWriteStateSetMask(&cw, 0, mask);
    dkCmdBufBindColorWriteState(cmd(), &cw);
    DkBlendState bs;
    dkBlendStateDefaults(&bs);
    dkBlendStateSetOps(&bs, blend_op(c.blend_eq_rgb), blend_op(c.blend_eq_a));
    dkBlendStateSetFactors(&bs, factor(c.blend_src_rgb), factor(c.blend_dst_rgb), factor(c.blend_src_a), factor(c.blend_dst_a));
    dkCmdBufBindBlendState(cmd(), 0, &bs);
    DkDepthStencilState ds;
    dkDepthStencilStateDefaults(&ds);
    ds.depthTestEnable = c.depth_test;
    ds.depthWriteEnable = c.depth_test && c.depth_mask;
    ds.depthCompareOp = compare(c.depth_func);
    dkCmdBufBindDepthStencilState(cmd(), &ds);
}

bool emit_program(Program& pr) {
    bound.sync();
    if (bound.vertex != pr.vertex || bound.fragment != pr.fragment) {
        DkShader const* shaders[] = {&pr.vertex->shader, &pr.fragment->shader};
        dkCmdBufBindShaders(cmd(), DkStageFlag_GraphicsMask, shaders, 2);
        bound.vertex = pr.vertex; bound.fragment = pr.fragment;
    }
    // Loose uniform blocks: re-uploaded once per submission or when changed.
    const uint64_t seq = recording_seq();
    auto upload = [&](std::vector<uint8_t>& data, bool& dirty, DkGpuAddr& addr, int binding, DkStage stage) {
        if (data.empty() || binding < 0) return;
        if (dirty || pr.upload_seq != seq || !addr) {
            Alloc a = transient(uint32_t((data.size() + 255) & ~size_t(255)), DK_UNIFORM_BUF_ALIGNMENT);
            if (!a) return;
            std::memcpy(a.cpu, data.data(), data.size());
            addr = a.gpu;
            dirty = false;
        }
        dkCmdBufBindUniformBuffer(cmd(), stage, uint32_t(binding), addr, uint32_t((data.size() + 255) & ~size_t(255)));
    };
    const bool fresh = pr.upload_seq != seq;
    if (fresh) pr.vertex_dirty = pr.fragment_dirty = true;
    upload(pr.vertex_data, pr.vertex_dirty, pr.vertex_addr, pr.vertex->block_binding, DkStage_Vertex);
    upload(pr.fragment_data, pr.fragment_dirty, pr.fragment_addr, pr.fragment->block_binding, DkStage_Fragment);
    pr.upload_seq = seq;
    return true;
}

void emit_uniform_buffers() {
    auto& c = ctx();
    for (unsigned i = 0; i < c.uniform_ranges.size(); ++i) {
        const auto& r = c.uniform_ranges[i];
        Buffer* b = r.buffer ? buffer(r.buffer) : nullptr;
        if (!b || !b->memory) continue;
        uint32_t size = r.size ? uint32_t(r.size) : b->size - uint32_t(r.offset);
        // Never past the allocation (the GPU faults on unmapped reads).
        const uint32_t room = b->memory.size > uint32_t(r.offset) ? b->memory.size - uint32_t(r.offset) : 0;
        size = std::min<uint32_t>(std::min<uint32_t>((size + 255) & ~255u, room), DK_UNIFORM_BUF_MAX_SIZE);
        if (!size) continue;
        const DkGpuAddr addr = b->memory.gpu + DkGpuAddr(r.offset);
        bound.sync();
        if (bound.ubo[i].first == addr && bound.ubo[i].second == size) continue;
        bound.ubo[i] = {addr, size};
        dkCmdBufBindUniformBuffer(cmd(), DkStage_Vertex, i, addr, size);
        dkCmdBufBindUniformBuffer(cmd(), DkStage_Fragment, i, addr, size);
    }
}

void emit_textures(Program& pr) {
    auto& c = ctx();
    bind_descriptor_sets();
    for (int stage = 0; stage < 2; ++stage) {
        const LoadedShader* s = stage ? pr.fragment : pr.vertex;
        for (const auto& [name, binding] : s->samplers) {
            if (binding < 0 || binding >= 32) continue;
            const int unit = pr.sampler_unit[binding];
            Texture* t = (unit >= 0 && unit < 32) ? texture(c.texture_units[unit]) : nullptr;
            if (!t || !t->levels) t = dummy_texture();
            DkSampler ds;
            auto so = c.sampler_units[unit] ? c.samplers.find(c.sampler_units[unit]) : c.samplers.end();
            if (so != c.samplers.end()) {
                const Sampler& p = *so->second;
                ds = make_sampler(p.min_filter, p.mag_filter, p.wrap_s, p.wrap_t, p.min_lod, p.max_lod, p.lod_bias, p.anisotropy,
                                  t->base_level, t->max_level, t->levels);
            } else
                ds = make_sampler(t->min_filter, t->mag_filter, t->wrap_s, t->wrap_t, t->min_lod, t->max_lod, t->lod_bias, t->anisotropy,
                                  t->base_level, t->max_level, t->levels);
            const uint32_t sampler = sampler_descriptor(ds);
            bind_descriptor_sets();
            const DkResHandle handle = dkMakeTextureHandle(t->descriptor, sampler);
            bound.sync();
            if (bound.textures[stage][binding] == handle) continue;
            bound.textures[stage][binding] = handle;
            dkCmdBufBindTexture(cmd(), stage ? DkStage_Fragment : DkStage_Vertex, uint32_t(binding), handle);
        }
    }
}

bool attrib_format(const VertexAttrib& a, DkVtxAttribSize& size, DkVtxAttribType& type) {
    const int n = std::max(1, std::min(4, a.size));
    static const DkVtxAttribSize s32[] = {DkVtxAttribSize_1x32, DkVtxAttribSize_2x32, DkVtxAttribSize_3x32, DkVtxAttribSize_4x32};
    static const DkVtxAttribSize s16[] = {DkVtxAttribSize_1x16, DkVtxAttribSize_2x16, DkVtxAttribSize_3x16, DkVtxAttribSize_4x16};
    static const DkVtxAttribSize s8[] = {DkVtxAttribSize_1x8, DkVtxAttribSize_2x8, DkVtxAttribSize_3x8, DkVtxAttribSize_4x8};
    switch (a.type) {
    case GL_FLOAT: size = s32[n - 1]; type = DkVtxAttribType_Float; return true;
    case GL_UNSIGNED_INT: size = s32[n - 1]; type = a.integer ? DkVtxAttribType_Uint : DkVtxAttribType_Uscaled; return true;
    case GL_INT: size = s32[n - 1]; type = a.integer ? DkVtxAttribType_Sint : DkVtxAttribType_Sscaled; return true;
    case GL_UNSIGNED_SHORT: size = s16[n - 1]; type = a.integer ? DkVtxAttribType_Uint : a.normalized ? DkVtxAttribType_Unorm : DkVtxAttribType_Uscaled; return true;
    case GL_SHORT: size = s16[n - 1]; type = a.integer ? DkVtxAttribType_Sint : a.normalized ? DkVtxAttribType_Snorm : DkVtxAttribType_Sscaled; return true;
    case GL_UNSIGNED_BYTE: size = s8[n - 1]; type = a.integer ? DkVtxAttribType_Uint : a.normalized ? DkVtxAttribType_Unorm : DkVtxAttribType_Uscaled; return true;
    case GL_BYTE: size = s8[n - 1]; type = a.integer ? DkVtxAttribType_Sint : a.normalized ? DkVtxAttribType_Snorm : DkVtxAttribType_Sscaled; return true;
    default: return false;
    }
}

void emit_vertex_input(Program& pr) {
    auto& c = ctx();
    VertexArray& v = c.vao();
    std::array<DkVtxAttribState, 16> attribs{};
    std::array<DkVtxBufferState, 16> states{};
    std::array<DkBufExtents, 16> extents{};
    std::array<int, 16> slot_of_binding;
    slot_of_binding.fill(-1);
    std::array<Buffer*, 16> binding_buf{};
    uint16_t binding_looked_up = 0;
    unsigned slots = 0, count = 0;
    uint32_t used = 0;
    // Constant (disabled-array) values: one stride-0 buffer, 16 bytes per location. Built on the
    // stack and uploaded only when different from the last upload of this submission.
    int constant_slot = -1;
    alignas(16) std::array<uint8_t, 256> constants{};
    for (const auto& [loc, kind] : pr.vertex->attributes) {
        if (loc < 0 || loc >= 16) continue;
        used |= 1u << loc;
        count = std::max(count, unsigned(loc) + 1);
        const VertexAttrib& a = v.attribs[loc];
        Buffer* b = nullptr;
        if (a.enabled && a.binding < 16) {
            if (!(binding_looked_up & (1u << a.binding))) {
                binding_buf[a.binding] = buffer(v.bindings[a.binding].buffer);
                binding_looked_up |= uint16_t(1u << a.binding);
            }
            b = binding_buf[a.binding];
        }
        DkVtxAttribSize size; DkVtxAttribType type;
        if (a.enabled && b && b->memory && attrib_format(a, size, type)) {
            int& slot = slot_of_binding[a.binding];
            if (slot < 0) {
                slot = int(slots++);
                const auto& vb = v.bindings[a.binding];
                extents[slot].addr = b->memory.gpu + DkGpuAddr(vb.offset);
                extents[slot].size = b->size > uint32_t(vb.offset) ? b->size - uint32_t(vb.offset) : 0;
                states[slot].stride = uint32_t(vb.stride);
                states[slot].divisor = vb.divisor;
            }
            attribs[loc] = {};
            attribs[loc].bufferId = uint32_t(slot);
            attribs[loc].offset = a.relative_offset;
            attribs[loc].size = size;
            attribs[loc].type = type;
            continue;
        }
        if (constant_slot < 0) constant_slot = int(slots++);
        const auto& g = c.generic[loc];
        const bool integer = kind[0] == 'i' || kind[0] == 'u';
        uint8_t* dst = constants.data() + loc * 16;
        if (integer) std::memcpy(dst, g.u, 16);
        else std::memcpy(dst, g.f, 16);
        attribs[loc] = {};
        attribs[loc].bufferId = uint32_t(constant_slot);
        attribs[loc].offset = uint32_t(loc * 16);
        attribs[loc].size = DkVtxAttribSize_4x32;
        attribs[loc].type = integer ? (kind[0] == 'i' ? DkVtxAttribType_Sint : DkVtxAttribType_Uint) : DkVtxAttribType_Float;
    }
    // Locations the shader does not read still need a legal format: a zeroed entry (size 0) is an
    // illegal value and the GPU rejects the command list (console: "GPU rejected command list" in
    // gameplay, whose vertex shaders read sparse locations). They become fixed (constant) attributes.
    for (unsigned loc = 0; loc < count; ++loc) {
        if (used & (1u << loc)) continue;
        attribs[loc] = {};
        attribs[loc].isFixed = 1;
        attribs[loc].size = DkVtxAttribSize_4x32;
        attribs[loc].type = DkVtxAttribType_Float;
    }
    auto& e = emitted_vertex;
    e.sync();
    if (constant_slot >= 0) {
        if (!e.constants_gpu || std::memcmp(e.constants.data(), constants.data(), constants.size())) {
            Alloc a = transient(256, 16);
            if (!a) return;
            std::memcpy(a.cpu, constants.data(), constants.size());
            e.constants = constants;
            e.constants_gpu = a.gpu;
        }
        extents[constant_slot].addr = e.constants_gpu;
        extents[constant_slot].size = 256;
        states[constant_slot].stride = 0;
        states[constant_slot].divisor = 0;
    }
    // Re-bind only what changed since the last draw of this submission (2026-11-30 console: the
    // GL thread was the bottleneck; the renderer's draws mostly share their vertex layout).
    if (count && (count != e.count || std::memcmp(attribs.data(), e.attribs.data(), count * sizeof(DkVtxAttribState)))) {
        dkCmdBufBindVtxAttribState(cmd(), attribs.data(), count);
        e.count = count;
        std::memcpy(e.attribs.data(), attribs.data(), count * sizeof(DkVtxAttribState));
    }
    if (slots) {
        bool same_states = slots == e.slots, same_extents = slots == e.slots;
        for (unsigned i = 0; i < slots && (same_states || same_extents); ++i) {
            same_states = same_states && states[i].stride == e.states[i].stride && states[i].divisor == e.states[i].divisor;
            same_extents = same_extents && extents[i].addr == e.extents[i].addr && extents[i].size == e.extents[i].size;
        }
        if (!same_states) dkCmdBufBindVtxBufferState(cmd(), states.data(), slots);
        if (!same_extents) dkCmdBufBindVtxBuffers(cmd(), 0, extents.data(), slots);
        e.slots = slots;
        for (unsigned i = 0; i < slots; ++i) { e.states[i] = states[i]; e.extents[i] = extents[i]; }
    }
}

Program* prepare_draw() {
    auto& c = ctx();
    Program* pr = program(c.current_program);
    if (!pr || !pr->linked) return nullptr;
    bind_target();
    emit_viewport_scissor(false);
    emit_fixed_state();
    emit_program(*pr);
    emit_uniform_buffers();
    emit_textures(*pr);
    emit_vertex_input(*pr);
    return pr;
}

bool index_buffer(GLenum type, const void* indices, uint32_t& first) {
    Buffer* b = buffer(ctx().vao().element_buffer);
    if (!b || !b->memory) { log("dkgl: indexed draw without an element buffer\n"); return false; }
    const DkIdxFormat f = type == GL_UNSIGNED_INT ? DkIdxFormat_Uint32 : type == GL_UNSIGNED_SHORT ? DkIdxFormat_Uint16 : DkIdxFormat_Uint8;
    const uint32_t bytes = type == GL_UNSIGNED_INT ? 4 : type == GL_UNSIGNED_SHORT ? 2 : 1;
    auto& e = emitted_vertex;
    e.sync();
    if (e.index_addr != b->memory.gpu || e.index_format != uint32_t(f)) {
        dkCmdBufBindIdxBuffer(cmd(), f, b->memory.gpu);
        e.index_addr = b->memory.gpu;
        e.index_format = uint32_t(f);
    }
    first = uint32_t(reinterpret_cast<uintptr_t>(indices) / bytes);
    return true;
}

Texture* read_color(GLint& level) {
    Texture *color, *depth;
    resolve_target(ctx().read_fb, color, level, depth);
    return color;
}
} // namespace
void destroy_dummy_texture() {
    dummy_tex.reset();
    bound = Bound{};
    emitted = Emitted{};
    emitted_fixed = EmittedFixed{};
    emitted_vertex = EmittedVertex{};
}
} // namespace dkgl

using namespace dkgl;

extern "C" {
void glViewport(GLint x, GLint y, GLsizei w, GLsizei h) { auto& c = ctx(); c.viewport[0] = x; c.viewport[1] = y; c.viewport[2] = w; c.viewport[3] = h; }
void glScissor(GLint x, GLint y, GLsizei w, GLsizei h) { auto& c = ctx(); c.scissor[0] = x; c.scissor[1] = y; c.scissor[2] = w; c.scissor[3] = h; }
void glDepthRangef(GLfloat n, GLfloat f) { ctx().depth_near = n; ctx().depth_far = f; }
void glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { auto& c = ctx(); c.clear_color[0] = r; c.clear_color[1] = g; c.clear_color[2] = b; c.clear_color[3] = a; }
void glClearDepthf(GLfloat d) { ctx().clear_depth = d; }
void glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) { ctx().color_mask = {r != 0, g != 0, b != 0, a != 0}; ctx().state_dirty = true; }
void glDepthMask(GLboolean m) { ctx().depth_mask = m; ctx().state_dirty = true; }
void glDepthFunc(GLenum f) { ctx().depth_func = f; ctx().state_dirty = true; }
void glCullFace(GLenum f) { ctx().cull_face = f; ctx().state_dirty = true; }
void glFrontFace(GLenum f) { ctx().front_face = f; ctx().state_dirty = true; }
void glBlendFunc(GLenum s, GLenum d) { auto& c = ctx(); c.blend_src_rgb = c.blend_src_a = s; c.blend_dst_rgb = c.blend_dst_a = d; c.state_dirty = true; }
void glBlendFuncSeparate(GLenum sr, GLenum dr, GLenum sa, GLenum da) {
    auto& c = ctx(); c.blend_src_rgb = sr; c.blend_dst_rgb = dr; c.blend_src_a = sa; c.blend_dst_a = da; c.state_dirty = true;
}
void glBlendEquation(GLenum e) { ctx().blend_eq_rgb = ctx().blend_eq_a = e; ctx().state_dirty = true; }
void glBlendEquationSeparate(GLenum rgb, GLenum a) { ctx().blend_eq_rgb = rgb; ctx().blend_eq_a = a; ctx().state_dirty = true; }

void glClear(GLbitfield mask) {
    auto& c = ctx();
    bind_target();
    emit_viewport_scissor(false); // GL clears honour the scissor test
    if (mask & GL_COLOR_BUFFER_BIT) {
        const uint32_t m = (c.color_mask[0] ? DkColorMask_R : 0) | (c.color_mask[1] ? DkColorMask_G : 0) |
                           (c.color_mask[2] ? DkColorMask_B : 0) | (c.color_mask[3] ? DkColorMask_A : 0);
        if (m) dkCmdBufClearColorFloat(cmd(), 0, m, c.clear_color[0], c.clear_color[1], c.clear_color[2], c.clear_color[3]);
    }
    if ((mask & GL_DEPTH_BUFFER_BIT) && c.depth_mask) dkCmdBufClearDepthStencil(cmd(), true, c.clear_depth, 0, 0);
}

void glDrawArrays(GLenum mode, GLint first, GLsizei count) {
    if (count > 0 && prepare_draw()) { trace("draw", ctx().current_program, mode, first, count); dkCmdBufDraw(cmd(), primitive(mode), uint32_t(count), 1, uint32_t(first), 0); }
}
void glDrawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei instances) {
    if (count > 0 && instances > 0 && prepare_draw()) dkCmdBufDraw(cmd(), primitive(mode), uint32_t(count), uint32_t(instances), uint32_t(first), 0);
}
static void draw_indexed(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei instances, GLint base_vertex) {
    if (count <= 0 || instances <= 0 || !prepare_draw()) return;
    uint32_t first = 0;
    if (!index_buffer(type, indices, first)) return;
    trace("draw_indexed", ctx().current_program, int64_t(first) << 32 | uint32_t(count), instances, base_vertex);
    dkCmdBufDrawIndexed(cmd(), primitive(mode), uint32_t(count), uint32_t(instances), first, base_vertex, 0);
}
void glDrawElements(GLenum mode, GLsizei count, GLenum type, const void* indices) { draw_indexed(mode, count, type, indices, 1, 0); }
void glDrawElementsBaseVertex(GLenum mode, GLsizei count, GLenum type, const void* indices, GLint base) { draw_indexed(mode, count, type, indices, 1, base); }
void glDrawElementsInstanced(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei n) { draw_indexed(mode, count, type, indices, n, 0); }
void glDrawElementsInstancedBaseVertex(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei n, GLint base) {
    draw_indexed(mode, count, type, indices, n, base);
}
void glDrawRangeElements(GLenum mode, GLuint, GLuint, GLsizei count, GLenum type, const void* indices) { draw_indexed(mode, count, type, indices, 1, 0); }
void glDrawRangeElementsBaseVertex(GLenum mode, GLuint, GLuint, GLsizei count, GLenum type, const void* indices, GLint base) {
    draw_indexed(mode, count, type, indices, 1, base);
}
void glDispatchCompute(GLuint, GLuint, GLuint) { log("dkgl: compute dispatch is not supported\n"); }

void glBlitFramebuffer(GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield mask, GLenum filter) {
    auto& c = ctx();
    Texture *src_color, *src_depth, *dst_color, *dst_depth;
    GLint src_level, dst_level;
    resolve_target(c.read_fb, src_color, src_level, src_depth);
    resolve_target(c.draw_fb, dst_color, dst_level, dst_depth);
    uint32_t flags = filter == GL_LINEAR ? DkBlitFlag_FilterLinear : DkBlitFlag_FilterNearest;
    if ((sx1 < sx0) != (dx1 < dx0)) flags |= DkBlitFlag_FlipX;
    if ((sy1 < sy0) != (dy1 < dy0)) flags |= DkBlitFlag_FlipY;
    const DkImageRect s = {uint32_t(std::min(sx0, sx1)), uint32_t(std::min(sy0, sy1)), 0, uint32_t(std::abs(sx1 - sx0)), uint32_t(std::abs(sy1 - sy0)), 1};
    const DkImageRect d = {uint32_t(std::min(dx0, dx1)), uint32_t(std::min(dy0, dy1)), 0, uint32_t(std::abs(dx1 - dx0)), uint32_t(std::abs(dy1 - dy0)), 1};
    dkCmdBufBarrier(cmd(), DkBarrier_Fragments, 0);
    auto blit = [&](Texture* a, GLint al, Texture* b, GLint bl) {
        if (!a || !b || !level_ok(*a, al, s.x, s.y, s.width, s.height, "blit source") ||
            !level_ok(*b, bl, d.x, d.y, d.width, d.height, "blit destination")) return;
        DkImageView sv = view_of(*a, al), dv = view_of(*b, bl);
        dkCmdBufBlitImage(cmd(), &sv, &s, &dv, &d, flags, 0);
    };
    trace("blit", c.read_fb, c.draw_fb, int64_t(s.width) << 16 | s.height, int64_t(d.width) << 16 | d.height);
    if (mask & GL_COLOR_BUFFER_BIT) blit(src_color, src_level, dst_color, dst_level);
    if (mask & GL_DEPTH_BUFFER_BIT) {
        static unsigned warned = 0;
        if (s.width != d.width || s.height != d.height) { if (warned++ < 4) log("dkgl: scaled depth blit is not supported\n"); }
        else if (src_depth && dst_depth && src_depth->levels && dst_depth->levels) {
            DkImageView sv = view_of(*src_depth), dv = view_of(*dst_depth);
            dkCmdBufCopyImage(cmd(), &sv, &s, &dv, &d, flags & DkBlitFlag_Flip_Mask);
        }
    }
    dkCmdBufBarrier(cmd(), DkBarrier_Primitives, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
}

void glCopyTexSubImage2D(GLenum, GLint level, GLint xo, GLint yo, GLint x, GLint y, GLsizei w, GLsizei h) {
    auto& c = ctx();
    GLint src_level;
    Texture* src = read_color(src_level);
    Texture* dst = c.active_texture < c.texture_units.size() ? texture(c.texture_units[c.active_texture]) : nullptr;
    if (!src || !dst || !level_ok(*src, src_level, x, y, w, h, "copy source") || !level_ok(*dst, level, xo, yo, w, h, "copy destination")) return;
    DkImageView sv = view_of(*src, src_level), dv = view_of(*dst, level);
    const DkImageRect s = {uint32_t(x), uint32_t(y), 0, uint32_t(w), uint32_t(h), 1};
    const DkImageRect d = {uint32_t(xo), uint32_t(yo), 0, uint32_t(w), uint32_t(h), 1};
    dkCmdBufBarrier(cmd(), DkBarrier_Fragments, 0);
    trace("copytex", src->width, dst->width, int64_t(w) << 16 | h, level);
    dkCmdBufCopyImage(cmd(), &sv, &s, &dv, &d, 0);
    dkCmdBufBarrier(cmd(), DkBarrier_Primitives, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
}

void glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void* data) {
    auto& c = ctx();
    if (w <= 0 || h <= 0) return;
    if (format != GL_RGBA || type != GL_UNSIGNED_BYTE) { log("dkgl: glReadPixels format 0x%x/0x%x unsupported\n", format, type); return; }
    GLint level;
    Texture* src = read_color(level);
    if (!src || !level_ok(*src, level, x, y, w, h, "readback")) return;
    DkImageView sv = view_of(*src, level);
    const DkImageRect r = {uint32_t(std::max(0, x)), uint32_t(std::max(0, y)), 0, uint32_t(w), uint32_t(h), 1};
    dkCmdBufBarrier(cmd(), DkBarrier_Fragments, 0);
    trace("readpixels", x, y, w, h);
    const uint32_t bytes = uint32_t(w) * uint32_t(h) * 4;
    if (Buffer* pack = c.pack_buffer ? buffer(c.pack_buffer) : nullptr) {
        // Asynchronous readback into a pack buffer: glMapBufferRange waits for this submission.
        const uintptr_t offset = reinterpret_cast<uintptr_t>(data);
        if (!pack->memory || offset + bytes > pack->size) return;
        DkCopyBuf dst = {pack->memory.gpu + offset, 0, 0};
        dkCmdBufCopyImageToBuffer(cmd(), &sv, &r, &dst, 0);
        pack->last_gpu_write = recording_seq();
        flush();
        return;
    }
    Alloc staging = buffer_heap().alloc(bytes, 256);
    if (!staging) return;
    DkCopyBuf dst = {staging.gpu, 0, 0};
    dkCmdBufCopyImageToBuffer(cmd(), &sv, &r, &dst, 0);
    wait(flush());
    std::memcpy(data, staging.cpu, bytes);
    buffer_heap().free(staging);
}
} // extern "C"
