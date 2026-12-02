#pragma once
// Reusable ARM64 NEON HLE math primitives for GameCube -> Nintendo Switch static ports.
// Header-only: #include "gc_hle_neon.hpp" and bind your game's f_80xxxxxx addresses in prepare.py.
// Big-endian GameCube 3x4 row-major matrices (48 bytes = 12 big-endian float32).

#include <cmath>
#include <cstdint>
#include <cstring>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace gc_hle {

inline std::uint32_t load_be_u32(const std::uint8_t* p) {
    std::uint32_t w;
    std::memcpy(&w, p, 4);
    return __builtin_bswap32(w);
}

inline void store_be_u32(std::uint8_t* p, std::uint32_t w) {
    w = __builtin_bswap32(w);
    std::memcpy(p, &w, 4);
}

inline float load_be_f32(const std::uint8_t* p) {
    std::uint32_t w;
    std::memcpy(&w, p, 4);
    w = __builtin_bswap32(w);
    float f;
    std::memcpy(&f, &w, 4);
    return f;
}

inline void store_be_f32(std::uint8_t* p, float f) {
    std::uint32_t w;
    std::memcpy(&w, &f, 4);
    w = __builtin_bswap32(w);
    std::memcpy(p, &w, 4);
}

// Load 3x4 big-endian GameCube matrix (48 bytes) into host little-endian float[12].
inline void load_mtx_neon(const std::uint8_t* be_src, float out[12]) {
#if defined(__aarch64__)
    const uint8x16_t r0 = vrev32q_u8(vld1q_u8(be_src + 0));
    const uint8x16_t r1 = vrev32q_u8(vld1q_u8(be_src + 16));
    const uint8x16_t r2 = vrev32q_u8(vld1q_u8(be_src + 32));
    vst1q_f32(out + 0, vreinterpretq_f32_u8(r0));
    vst1q_f32(out + 4, vreinterpretq_f32_u8(r1));
    vst1q_f32(out + 8, vreinterpretq_f32_u8(r2));
#else
    for (int i = 0; i < 12; ++i) out[i] = load_be_f32(be_src + i * 4);
#endif
}

// Store host little-endian float[12] into 3x4 big-endian GameCube matrix (48 bytes).
inline void store_mtx_neon(std::uint8_t* be_dst, const float in[12]) {
#if defined(__aarch64__)
    const uint8x16_t r0 = vrev32q_u8(vreinterpretq_u8_f32(vld1q_f32(in + 0)));
    const uint8x16_t r1 = vrev32q_u8(vreinterpretq_u8_f32(vld1q_f32(in + 4)));
    const uint8x16_t r2 = vrev32q_u8(vreinterpretq_u8_f32(vld1q_f32(in + 8)));
    vst1q_u8(be_dst + 0, r0);
    vst1q_u8(be_dst + 16, r1);
    vst1q_u8(be_dst + 32, r2);
#else
    for (int i = 0; i < 12; ++i) store_be_f32(be_dst + i * 4, in[i]);
#endif
}

// Multiply two 3x4 affine matrices (out = a * b); safe when out aliases a or b.
inline void mtx_concat_neon(const float a[12], const float b[12], float out[12]) {
#if defined(__aarch64__)
    const float32x4_t b0 = vld1q_f32(b + 0);
    const float32x4_t b1 = vld1q_f32(b + 4);
    const float32x4_t b2 = vld1q_f32(b + 8);
    const float32x4_t a0 = vld1q_f32(a + 0);
    const float32x4_t a1 = vld1q_f32(a + 4);
    const float32x4_t a2 = vld1q_f32(a + 8);
    const float32x4_t mask_t = {0.0f, 0.0f, 0.0f, 1.0f};

    float32x4_t r0 = vmulq_laneq_f32(b0, a0, 0);
    r0 = vfmaq_laneq_f32(r0, b1, a0, 1);
    r0 = vfmaq_laneq_f32(r0, b2, a0, 2);
    r0 = vfmaq_laneq_f32(r0, mask_t, a0, 3);

    float32x4_t r1 = vmulq_laneq_f32(b0, a1, 0);
    r1 = vfmaq_laneq_f32(r1, b1, a1, 1);
    r1 = vfmaq_laneq_f32(r1, b2, a1, 2);
    r1 = vfmaq_laneq_f32(r1, mask_t, a1, 3);

    float32x4_t r2 = vmulq_laneq_f32(b0, a2, 0);
    r2 = vfmaq_laneq_f32(r2, b1, a2, 1);
    r2 = vfmaq_laneq_f32(r2, b2, a2, 2);
    r2 = vfmaq_laneq_f32(r2, mask_t, a2, 3);

    vst1q_f32(out + 0, r0);
    vst1q_f32(out + 4, r1);
    vst1q_f32(out + 8, r2);
#else
    float r[12];
    for (int row = 0; row < 3; ++row) {
        const float x = a[row * 4 + 0];
        const float y = a[row * 4 + 1];
        const float z = a[row * 4 + 2];
        const float w = a[row * 4 + 3];
        r[row * 4 + 0] = std::fmaf(x, b[0], std::fmaf(y, b[4], z * b[8]));
        r[row * 4 + 1] = std::fmaf(x, b[1], std::fmaf(y, b[5], z * b[9]));
        r[row * 4 + 2] = std::fmaf(x, b[2], std::fmaf(y, b[6], z * b[10]));
        r[row * 4 + 3] = std::fmaf(x, b[3], std::fmaf(y, b[7], std::fmaf(z, b[11], w)));
    }
    std::memcpy(out, r, sizeof(r));
#endif
}

// Weighted accumulate: acc[0..11] = fma(weight, src[0..11], acc[0..11]).
inline void mtx_scale_add_neon(float weight, const float src[12], float acc[12]) {
#if defined(__aarch64__)
    vst1q_f32(acc + 0, vfmaq_n_f32(vld1q_f32(acc + 0), vld1q_f32(src + 0), weight));
    vst1q_f32(acc + 4, vfmaq_n_f32(vld1q_f32(acc + 4), vld1q_f32(src + 4), weight));
    vst1q_f32(acc + 8, vfmaq_n_f32(vld1q_f32(acc + 8), vld1q_f32(src + 8), weight));
#else
    for (int i = 0; i < 12; ++i) acc[i] = std::fmaf(weight, src[i], acc[i]);
#endif
}

// 3x3 inverse-transpose of a 3x4 matrix (PSMTXInvXpose); returns false if singular.
inline bool mtx_invxpose_fast(const float m[12], float out[12]) {
    const float m00 = m[0], m01 = m[1], m02 = m[2];
    const float m10 = m[4], m11 = m[5], m12 = m[6];
    const float m20 = m[8], m21 = m[9], m22 = m[10];
    const float c00 = std::fmaf(m11, m22, -(m21 * m12));
    const float c01 = std::fmaf(m12, m20, -(m22 * m10));
    const float c02 = std::fmaf(m10, m21, -(m11 * m20));
    const float c10 = std::fmaf(m21, m02, -(m01 * m22));
    const float c11 = std::fmaf(m22, m00, -(m02 * m20));
    const float c12 = std::fmaf(m01, m20, -(m00 * m21));
    const float c20 = std::fmaf(m01, m12, -(m11 * m02));
    const float c21 = std::fmaf(m02, m10, -(m12 * m00));
    const float c22 = std::fmaf(m00, m11, -(m01 * m10));
    const float det = std::fmaf(m20, c20, std::fmaf(m10, c10, m00 * c00));
    if (det == 0.0f) return false;
    const float inv = 1.0f / det;
    out[0] = c00 * inv; out[1] = c01 * inv; out[2] = c02 * inv; out[3] = 0.0f;
    out[4] = c10 * inv; out[5] = c11 * inv; out[6] = c12 * inv; out[7] = 0.0f;
    out[8] = c20 * inv; out[9] = c21 * inv; out[10] = c22 * inv; out[11] = 0.0f;
    return true;
}

// Euler ZYX Scale-Rotate-Translate 3x4 matrix builder with optional Maya Segment-Scale-Compensate.
inline void mtx_make_srt_fast(
    const float s[3], const float r[3], const float t[3],
    const float* parent_scale, float out[12]) {
    const float sx_r = static_cast<float>(std::sin(static_cast<double>(r[0])));
    const float cx_r = static_cast<float>(std::cos(static_cast<double>(r[0])));
    const float sy_r = static_cast<float>(std::sin(static_cast<double>(r[1])));
    const float cy_r = static_cast<float>(std::cos(static_cast<double>(r[1])));
    const float sz_r = static_cast<float>(std::sin(static_cast<double>(r[2])));
    const float cz_r = static_cast<float>(std::cos(static_cast<double>(r[2])));

    float s00 = s[0], s10 = s[0], s20 = s[0];
    float s01 = s[1], s11 = s[1], s21 = s[1];
    float s02 = s[2], s12 = s[2], s22 = s[2];
    if (parent_scale) {
        const float px = parent_scale[0], py = parent_scale[1], pz = parent_scale[2];
        const float ipx = static_cast<float>(1.0 / static_cast<double>(px));
        const float ipy = static_cast<float>(1.0 / static_cast<double>(py));
        const float ipz = static_cast<float>(1.0 / static_cast<double>(pz));
        s10 = s[0] * (px * ipy); s20 = s[0] * (px * ipz);
        s01 = s[1] * (py * ipx); s21 = s[1] * (py * ipz);
        s02 = s[2] * (pz * ipx); s12 = s[2] * (pz * ipy);
    }
    const float sx_sy = sx_r * sy_r;
    const float cx_sy = cx_r * sy_r;
    out[0]  = cz_r * (s00 * cy_r);
    out[1]  = s01 * std::fmaf(cz_r, sx_sy, -(cx_r * sz_r));
    out[2]  = s02 * std::fmaf(cz_r, cx_sy,  (sx_r * sz_r));
    out[3]  = t[0];
    out[4]  = sz_r * (s10 * cy_r);
    out[5]  = s11 * std::fmaf(sz_r, sx_sy,  (cx_r * cz_r));
    out[6]  = s12 * std::fmaf(sz_r, cx_sy, -(sx_r * cz_r));
    out[7]  = t[1];
    out[8]  = (-s20) * sy_r;
    out[9]  = cy_r * (s21 * sx_r);
    out[10] = cy_r * (s22 * cx_r);
    out[11] = t[2];
}

// Official Dolphin SDK AXFXReverbStdCallback (3 channels x 160 int32 samples, big-endian GC RAM).
// `resolve_rw(ea, size)` must return a host writable pointer to GC RAM (e.g. fb_guest_write).
template <typename ResolveRW>
inline void ax_reverb_std_process(
    std::uint8_t* samples_3x160, std::uint8_t* ctx,
    float lp_in_scale, float mix_scale, ResolveRW&& resolve_rw) {
    const float ap_coef = load_be_f32(ctx + 240);
    const float damping = load_be_f32(ctx + 284);
    const float mix = load_be_f32(ctx + 280);
    const float wet = mix * mix_scale;
    const float dry = mix_scale - wet;
    const std::int32_t pre_len = static_cast<std::int32_t>(load_be_u32(ctx + 288));

    for (std::uint32_t ch = 0; ch < 3; ++ch) {
        const float c0_coef = load_be_f32(ctx + 244 + ch * 8);
        const float c1_coef = load_be_f32(ctx + 248 + ch * 8);
        float lp_last = load_be_f32(ctx + 268 + ch * 4);
        const std::uint32_t pre_buf_ea = load_be_u32(ctx + 292 + ch * 4);
        std::uint32_t pre_ptr_ea = load_be_u32(ctx + 304 + ch * 4);
        const std::uint32_t pre_end_ea = pre_buf_ea + static_cast<std::uint32_t>(pre_len - 1) * 4u;
        std::uint8_t* pre_base = (pre_len > 0 && pre_buf_ea != 0) ? resolve_rw(pre_buf_ea, static_cast<std::uint32_t>(pre_len) * 4u) : nullptr;

        std::uint8_t* comb = ctx + 120 + ch * 40;
        std::uint8_t* ap = ctx + ch * 40;

        std::uint32_t w0 = load_be_u32(comb + 0), r0 = load_be_u32(comb + 4), len0 = load_be_u32(comb + 8);
        std::uint8_t* buf0 = resolve_rw(load_be_u32(comb + 12), len0);
        float last0 = load_be_f32(comb + 16);

        std::uint32_t w1 = load_be_u32(comb + 20), r1 = load_be_u32(comb + 24), len1 = load_be_u32(comb + 28);
        std::uint8_t* buf1 = resolve_rw(load_be_u32(comb + 32), len1);
        float last1 = load_be_f32(comb + 36);

        std::uint32_t aw0 = load_be_u32(ap + 0), ar0 = load_be_u32(ap + 4), alen0 = load_be_u32(ap + 8);
        std::uint8_t* abuf0 = resolve_rw(load_be_u32(ap + 12), alen0);
        float alast0 = load_be_f32(ap + 16);

        std::uint32_t aw1 = load_be_u32(ap + 20), ar1 = load_be_u32(ap + 24), alen1 = load_be_u32(ap + 28);
        std::uint8_t* abuf1 = resolve_rw(load_be_u32(ap + 32), alen1);
        float alast1 = load_be_f32(ap + 36);

        std::uint8_t* ch_samples = samples_3x160 + ch * 160u * 4u;
        for (int i = 0; i < 160; ++i) {
            const float in = static_cast<float>(static_cast<std::int32_t>(load_be_u32(ch_samples + i * 4)));
            float x = in;
            if (pre_len != 0 && pre_base) {
                const std::uint32_t off = pre_ptr_ea - pre_buf_ea;
                x = load_be_f32(pre_base + off);
                store_be_f32(pre_base + off, in);
                pre_ptr_ea += 4u;
                if (pre_ptr_ea == pre_end_ea) pre_ptr_ea = pre_buf_ea;
            }
            const float c0_in = std::fmaf(c0_coef, last0, x);
            const float c1_in = std::fmaf(c1_coef, last1, x);
            store_be_f32(buf0 + w0, c0_in);
            w0 += 4u; if (w0 == len0) w0 = 0u;
            store_be_f32(buf1 + w1, c1_in);
            w1 += 4u; if (w1 == len1) w1 = 0u;

            last0 = load_be_f32(buf0 + r0);
            r0 += 4u; if (r0 == len0) r0 = 0u;
            last1 = load_be_f32(buf1 + r1);
            r1 += 4u; if (r1 == len1) r1 = 0u;
            const float sum = last0 + last1;

            const float ap0_in = std::fmaf(ap_coef, alast0, sum);
            store_be_f32(abuf0 + aw0, ap0_in);
            const float ap0_out = std::fmaf(-ap_coef, ap0_in, alast0);
            aw0 += 4u; if (aw0 == alen0) aw0 = 0u;
            alast0 = load_be_f32(abuf0 + ar0);
            ar0 += 4u; if (ar0 == alen0) ar0 = 0u;

            const float lp = std::fmaf(damping, lp_last, ap0_out * lp_in_scale);
            lp_last = lp;

            const float ap1_in = std::fmaf(ap_coef, alast1, lp);
            store_be_f32(abuf1 + aw1, ap1_in);
            const float ap1_out = std::fmaf(-ap_coef, ap1_in, alast1);
            aw1 += 4u; if (aw1 == alen1) aw1 = 0u;
            alast1 = load_be_f32(abuf1 + ar1);
            ar1 += 4u; if (ar1 == alen1) ar1 = 0u;

            const float out = std::fmaf(wet, ap1_out, dry * in);
            store_be_u32(ch_samples + i * 4, static_cast<std::uint32_t>(static_cast<std::int32_t>(out)));
        }

        store_be_u32(comb + 0, w0); store_be_u32(comb + 4, r0);
        store_be_u32(comb + 20, w1); store_be_u32(comb + 24, r1);
        store_be_f32(comb + 16, last0); store_be_f32(comb + 36, last1);

        store_be_u32(ap + 0, aw0); store_be_u32(ap + 4, ar0);
        store_be_u32(ap + 20, aw1); store_be_u32(ap + 24, ar1);
        store_be_f32(ap + 16, alast0); store_be_f32(ap + 36, alast1);

        store_be_f32(ctx + 268 + ch * 4, lp_last);
        store_be_u32(ctx + 304 + ch * 4, pre_ptr_ea);
    }
}

} // namespace gc_hle
