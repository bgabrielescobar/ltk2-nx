// 0.8.39: Native ARM64 NEON HLE replacements for hot pure functions verified in LK2 (GR2E52 rev0)
// via on-console 0.8.38 PC sampler (logs-20261201-081427/logs/profile-pcs.txt).
// Reuses gc-switch-porting-kit/componentes/hle-neon/gc_hle_neon.hpp.
// Rollback: create sdmc:/switch/lostkingdoms2/no-native-hle.flag on SD.
#include "gcrt/recomp.h"
#include "memory_coherence.h"
#include "gc_hle_neon.hpp"
#include <cmath>
#include <cstdint>
#include <cstring>

extern "C" {
volatile std::uint8_t fb_native_hle_enabled = 1;
std::uint64_t fb_native_hle_calls[11] = {};

// Weak fallback declarations (resolved by lk2_game when linked; null in standalone unit test).
__attribute__((weak)) void f_800F7F04_guest(gc_ctx* c);
__attribute__((weak)) void f_800F8020_guest(gc_ctx* c);
__attribute__((weak)) void f_8012054C_guest(gc_ctx* c);
__attribute__((weak)) void f_8011FFE4_guest(gc_ctx* c);
__attribute__((weak)) void f_8000551C_guest(gc_ctx* c);
__attribute__((weak)) void f_80005434_guest(gc_ctx* c);
__attribute__((weak)) void f_80005464_guest(gc_ctx* c);
__attribute__((weak)) void f_800F7EA4_guest(gc_ctx* c);
__attribute__((weak)) void f_800F84E4_guest(gc_ctx* c);
__attribute__((weak)) void f_800F8538_guest(gc_ctx* c);
__attribute__((weak)) void f_800F87F4_guest(gc_ctx* c);
__attribute__((weak)) void f_800F8850_guest(gc_ctx* c);
}

namespace {
inline std::uint8_t* guest_read(std::uint32_t ea, std::size_t size) {
    const std::uint32_t phys = ea & 0x3fffffffu;
    if (!size || phys >= FB_MEM1_BYTES || size > FB_MEM1_BYTES - phys) return nullptr;
    fb_memory_cpu_touch(phys, size, 0);
    return gc_mem + phys;
}
inline std::uint8_t* guest_write(std::uint32_t ea, std::size_t size) {
    const std::uint32_t phys = ea & 0x3fffffffu;
    if (!size || phys >= FB_MEM1_BYTES || size > FB_MEM1_BYTES - phys) return nullptr;
    fb_memory_cpu_touch(phys, size, 1);
    fb_ram_tracking_mark_written(phys, size);
    return gc_mem + phys;
}
} // namespace

extern "C" {

// f_800F7F04 (recomp_021.c): PSMTXConcat(a = r3, b = r4, ab = r5)
void fb_hle_PSMTXConcat(gc_ctx* c) {
    const std::uint8_t* a_ptr = guest_read(c->r[3], 48);
    const std::uint8_t* b_ptr = guest_read(c->r[4], 48);
    std::uint8_t* ab_ptr = guest_write(c->r[5], 48);
    if (!a_ptr || !b_ptr || !ab_ptr) {
        if (f_800F7F04_guest) f_800F7F04_guest(c);
        return;
    }
    alignas(16) float a[12], b[12], out[12];
    gc_hle::load_mtx_neon(a_ptr, a);
    gc_hle::load_mtx_neon(b_ptr, b);
    gc_hle::mtx_concat_neon(a, b, out);
    gc_hle::store_mtx_neon(ab_ptr, out);
    ++fb_native_hle_calls[0];
}

// f_800F8020 (recomp_021.c): PSMTXInverse(src = r3, inv = r4) -> r3 (1 = ok, 0 = singular)
void fb_hle_PSMTXInverse(gc_ctx* c) {
    const std::uint8_t* src_ptr = guest_read(c->r[3], 48);
    std::uint8_t* dst_ptr = guest_write(c->r[4], 48);
    if (!src_ptr || !dst_ptr) {
        if (f_800F8020_guest) f_800F8020_guest(c);
        return;
    }
    alignas(16) float m[12];
    gc_hle::load_mtx_neon(src_ptr, m);
    const float m00 = m[0], m01 = m[1], m02 = m[2], m03 = m[3];
    const float m10 = m[4], m11 = m[5], m12 = m[6], m13 = m[7];
    const float m20 = m[8], m21 = m[9], m22 = m[10], m23 = m[11];

    const float c00 = std::fmaf(m11, m22, -(m21 * m12));
    const float c10 = std::fmaf(m21, m02, -(m01 * m22));
    const float c20 = std::fmaf(m01, m12, -(m11 * m02));
    const float det = std::fmaf(m20, c20, std::fmaf(m10, c10, m00 * c00));
    if (det == 0.0f) {
        c->r[3] = 0;
        ++fb_native_hle_calls[1];
        return;
    }
    const float inv = 1.0f / det;
    const float c01 = std::fmaf(m12, m20, -(m22 * m10));
    const float c02 = std::fmaf(m10, m21, -(m11 * m20));
    const float c11 = std::fmaf(m22, m00, -(m02 * m20));
    const float c12 = std::fmaf(m01, m20, -(m00 * m21));
    const float c21 = std::fmaf(m02, m10, -(m12 * m00));
    const float c22 = std::fmaf(m00, m11, -(m01 * m10));

    alignas(16) float out[12];
    // Transpose of cofactor matrix * inv
    out[0] = c00 * inv; out[1] = c10 * inv; out[2]  = c20 * inv;
    out[4] = c01 * inv; out[5] = c11 * inv; out[6]  = c21 * inv;
    out[8] = c02 * inv; out[9] = c12 * inv; out[10] = c22 * inv;
    out[3]  = -(out[0] * m03 + out[1] * m13 + out[2]  * m23);
    out[7]  = -(out[4] * m03 + out[5] * m13 + out[6]  * m23);
    out[11] = -(out[8] * m03 + out[9] * m13 + out[10] * m23);

    gc_hle::store_mtx_neon(dst_ptr, out);
    c->r[3] = 1;
    ++fb_native_hle_calls[1];
}

// f_8012054C (recomp_027.c): MSL sin(double f1) -> f1
void fb_hle_sin(gc_ctx* c) {
    c->f[1] = std::sin(c->f[1]);
    ++fb_native_hle_calls[2];
}

// f_8011FFE4 (recomp_027.c): MSL cos(double f1) -> f1
void fb_hle_cos(gc_ctx* c) {
    c->f[1] = std::cos(c->f[1]);
    ++fb_native_hle_calls[3];
}

// f_8000551C (recomp_000.c): memmove(dst = r3, src = r4, n = r5) -> r3 unchanged
void fb_hle_memmove(gc_ctx* c) {
    const std::uint32_t dst_ea = c->r[3];
    const std::uint32_t src_ea = c->r[4];
    const std::uint32_t n = c->r[5];
    if (n == 0) {
        c->r[4] = (src_ea < dst_ea) ? src_ea : (src_ea - 1u);
        ++fb_native_hle_calls[4];
        return;
    }
    const std::uint8_t* src_ptr = guest_read(src_ea, n);
    std::uint8_t* dst_ptr = guest_write(dst_ea, n);
    if (!src_ptr || !dst_ptr) {
        if (f_8000551C_guest) f_8000551C_guest(c);
        return;
    }
    std::memmove(dst_ptr, src_ptr, n);
    c->r[4] = (src_ea < dst_ea) ? src_ea : (src_ea + n - 1u);
    ++fb_native_hle_calls[4];
}

// f_80005434 / f_80005464 (recomp_000.c): memset / __fill_mem(dst = r3, val = r4, n = r5)
void fb_hle_memset(gc_ctx* c) {
    const std::uint32_t n = c->r[5];
    if (n == 0) { ++fb_native_hle_calls[5]; return; }
    std::uint8_t* dst_ptr = guest_write(c->r[3], n);
    if (!dst_ptr) {
        if (f_80005434_guest) f_80005434_guest(c);
        return;
    }
    std::memset(dst_ptr, int(c->r[4] & 0xFFu), n);
    ++fb_native_hle_calls[5];
}
void fb_hle_fill_mem(gc_ctx* c) {
    const std::uint32_t n = c->r[5];
    if (n == 0) { ++fb_native_hle_calls[5]; return; }
    std::uint8_t* dst_ptr = guest_write(c->r[3], n);
    if (!dst_ptr) {
        if (f_80005464_guest) f_80005464_guest(c);
        return;
    }
    std::memset(dst_ptr, int(c->r[4] & 0xFFu), n);
    ++fb_native_hle_calls[5];
}

// f_800F7EA4 (recomp_021.c): PSMTXIdentity(m = r3)
void fb_hle_PSMTXIdentity(gc_ctx* c) {
    std::uint8_t* dst_ptr = guest_write(c->r[3], 48);
    if (!dst_ptr) {
        if (f_800F7EA4_guest) f_800F7EA4_guest(c);
        return;
    }
    alignas(16) static constexpr float kIdentity[12] = {
        1.f, 0.f, 0.f, 0.f,
        0.f, 1.f, 0.f, 0.f,
        0.f, 0.f, 1.f, 0.f
    };
    gc_hle::store_mtx_neon(dst_ptr, kIdentity);
    ++fb_native_hle_calls[6];
}

// f_800F84E4 (recomp_021.c): PSMTXMultVec(m = r3, src = r4, dst = r5)
void fb_hle_PSMTXMultVec(gc_ctx* c) {
    const std::uint8_t* m_ptr = guest_read(c->r[3], 48);
    const std::uint8_t* src_ptr = guest_read(c->r[4], 12);
    std::uint8_t* dst_ptr = guest_write(c->r[5], 12);
    if (!m_ptr || !src_ptr || !dst_ptr) {
        if (f_800F84E4_guest) f_800F84E4_guest(c);
        return;
    }
    alignas(16) float m[12];
    gc_hle::load_mtx_neon(m_ptr, m);
    const float sx = gc_hle::load_be_f32(src_ptr + 0);
    const float sy = gc_hle::load_be_f32(src_ptr + 4);
    const float sz = gc_hle::load_be_f32(src_ptr + 8);
    const float dx = std::fmaf(m[0], sx, std::fmaf(m[1], sy, std::fmaf(m[2], sz, m[3])));
    const float dy = std::fmaf(m[4], sx, std::fmaf(m[5], sy, std::fmaf(m[6], sz, m[7])));
    const float dz = std::fmaf(m[8], sx, std::fmaf(m[9], sy, std::fmaf(m[10], sz, m[11])));
    gc_hle::store_be_f32(dst_ptr + 0, dx);
    gc_hle::store_be_f32(dst_ptr + 4, dy);
    gc_hle::store_be_f32(dst_ptr + 8, dz);
    ++fb_native_hle_calls[7];
}

// f_800F8538 (recomp_021.c): PSMTXMultVecSR(m = r3, src = r4, dst = r5)
void fb_hle_PSMTXMultVecSR(gc_ctx* c) {
    const std::uint8_t* m_ptr = guest_read(c->r[3], 48);
    const std::uint8_t* src_ptr = guest_read(c->r[4], 12);
    std::uint8_t* dst_ptr = guest_write(c->r[5], 12);
    if (!m_ptr || !src_ptr || !dst_ptr) {
        if (f_800F8538_guest) f_800F8538_guest(c);
        return;
    }
    alignas(16) float m[12];
    gc_hle::load_mtx_neon(m_ptr, m);
    const float sx = gc_hle::load_be_f32(src_ptr + 0);
    const float sy = gc_hle::load_be_f32(src_ptr + 4);
    const float sz = gc_hle::load_be_f32(src_ptr + 8);
    const float dx = std::fmaf(m[0], sx, std::fmaf(m[1], sy, m[2] * sz));
    const float dy = std::fmaf(m[4], sx, std::fmaf(m[5], sy, m[6] * sz));
    const float dz = std::fmaf(m[8], sx, std::fmaf(m[9], sy, m[10] * sz));
    gc_hle::store_be_f32(dst_ptr + 0, dx);
    gc_hle::store_be_f32(dst_ptr + 4, dy);
    gc_hle::store_be_f32(dst_ptr + 8, dz);
    ++fb_native_hle_calls[8];
}

// f_800F87F4 (recomp_021.c): PSVECNormalize(src = r3, dst = r4)
void fb_hle_PSVECNormalize(gc_ctx* c) {
    const std::uint8_t* src_ptr = guest_read(c->r[3], 12);
    std::uint8_t* dst_ptr = guest_write(c->r[4], 12);
    if (!src_ptr || !dst_ptr) {
        if (f_800F87F4_guest) f_800F87F4_guest(c);
        return;
    }
    const float x = gc_hle::load_be_f32(src_ptr + 0);
    const float y = gc_hle::load_be_f32(src_ptr + 4);
    const float z = gc_hle::load_be_f32(src_ptr + 8);
    const float len2 = x * x + y * y + z * z;
    if (!(len2 > 0.0f)) {
        if (f_800F87F4_guest) f_800F87F4_guest(c);
        return;
    }
    const float inv = 1.0f / std::sqrt(len2);
    gc_hle::store_be_f32(dst_ptr + 0, x * inv);
    gc_hle::store_be_f32(dst_ptr + 4, y * inv);
    gc_hle::store_be_f32(dst_ptr + 8, z * inv);
    ++fb_native_hle_calls[9];
}

// f_800F8850 (recomp_021.c): PSVECMag(v = r3) -> f1
void fb_hle_PSVECMag(gc_ctx* c) {
    const std::uint8_t* src_ptr = guest_read(c->r[3], 12);
    if (!src_ptr) {
        if (f_800F8850_guest) f_800F8850_guest(c);
        return;
    }
    const float x = gc_hle::load_be_f32(src_ptr + 0);
    const float y = gc_hle::load_be_f32(src_ptr + 4);
    const float z = gc_hle::load_be_f32(src_ptr + 8);
    const float len2 = x * x + y * y + z * z;
    const float mag = (len2 > 0.0f) ? std::sqrt(len2) : 0.0f;
    c->f[1] = double(mag);
    c->ps1[1] = double(mag);
    ++fb_native_hle_calls[10];
}

} // extern "C"
