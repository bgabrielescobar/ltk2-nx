#include "gcrt/recomp.h"
#include "gc_hle_neon.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace gcrt {
[[noreturn]] void fatal(const char* fmt, ...) { std::fprintf(stderr, "FATAL: %s\n", fmt); std::abort(); }
}

extern "C" {
extern volatile std::uint8_t fb_native_hle_enabled;
extern std::uint64_t fb_native_hle_calls[11];
void fb_hle_PSMTXConcat(gc_ctx* c);
void fb_hle_PSMTXInverse(gc_ctx* c);
void fb_hle_sin(gc_ctx* c);
void fb_hle_cos(gc_ctx* c);
void fb_hle_memmove(gc_ctx* c);
void fb_hle_memset(gc_ctx* c);
void fb_hle_PSMTXIdentity(gc_ctx* c);
void fb_hle_PSMTXMultVec(gc_ctx* c);
void fb_hle_PSMTXMultVecSR(gc_ctx* c);
void fb_hle_PSVECNormalize(gc_ctx* c);
void fb_hle_PSVECMag(gc_ctx* c);
}

static bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }
static bool near_f(float a, float b, float eps = 1e-4f) { return near(a, b, eps); }

int main() {
    std::vector<std::uint8_t> ram(0x1800000);
    gc_mem = ram.data();
    gc_ctx c{};

    // 1. PSMTXConcat (including aliasing out == a)
    const float a[12] = {
        1.0f, 2.0f, 3.0f, 4.0f,
        0.5f, -1.0f, 2.0f, 5.0f,
        -2.0f, 0.25f, 1.5f, -3.0f
    };
    const float b[12] = {
        2.0f, 0.0f, -1.0f, 1.0f,
        1.0f, 3.0f, 0.5f, -2.0f,
        0.0f, -1.0f, 4.0f, 3.0f
    };
    const std::uint32_t ea_a = 0x80010000u, ea_b = 0x80010100u, ea_out = 0x80010200u;
    gc_hle::store_mtx_neon(gc_mem + (ea_a & 0x3fffffffu), a);
    gc_hle::store_mtx_neon(gc_mem + (ea_b & 0x3fffffffu), b);
    c.r[3] = ea_a; c.r[4] = ea_b; c.r[5] = ea_out;
    fb_hle_PSMTXConcat(&c);
    float got[12];
    gc_hle::load_mtx_neon(gc_mem + (ea_out & 0x3fffffffu), got);
    // Expected row 0: [1*2+2*1+3*0, 1*0+2*3+3*(-1), 1*(-1)+2*0.5+3*4, 1*1+2*(-2)+3*3+4] = [4, 3, 12, 10]
    assert(near(got[0], 4.0f) && near(got[1], 3.0f) && near(got[2], 12.0f) && near(got[3], 10.0f));
    // Aliasing: a = a * b
    c.r[3] = ea_a; c.r[4] = ea_b; c.r[5] = ea_a;
    fb_hle_PSMTXConcat(&c);
    float got_alias[12];
    gc_hle::load_mtx_neon(gc_mem + (ea_a & 0x3fffffffu), got_alias);
    for (int i = 0; i < 12; ++i) assert(near(got_alias[i], got[i]));

    // 2. PSMTXInverse: inv(b) * b == identity (including aliasing)
    c.r[3] = ea_b; c.r[4] = ea_out;
    fb_hle_PSMTXInverse(&c);
    assert(c.r[3] == 1);
    c.r[3] = ea_out; c.r[4] = ea_b; c.r[5] = ea_a;
    fb_hle_PSMTXConcat(&c);
    float id[12];
    gc_hle::load_mtx_neon(gc_mem + (ea_a & 0x3fffffffu), id);
    const float want_id[12] = {1,0,0,0, 0,1,0,0, 0,0,1,0};
    for (int i = 0; i < 12; ++i) assert(near(id[i], want_id[i], 1e-3f));

    // Singular matrix -> r3 == 0
    const float zero[12] = {};
    gc_hle::store_mtx_neon(gc_mem + (ea_a & 0x3fffffffu), zero);
    c.r[3] = ea_a; c.r[4] = ea_out;
    fb_hle_PSMTXInverse(&c);
    assert(c.r[3] == 0);

    // 3. MSL sin / cos
    c.f[1] = 1.2345;
    fb_hle_sin(&c);
    assert(std::fabs(c.f[1] - std::sin(1.2345)) < 1e-12);
    c.f[1] = -2.3456;
    fb_hle_cos(&c);
    assert(std::fabs(c.f[1] - std::cos(-2.3456)) < 1e-12);

    // 4. memmove (overlapping backward and forward)
    const std::uint32_t ea_buf = 0x80020000u;
    std::memcpy(gc_mem + (ea_buf & 0x3fffffffu), "ABCDEFGHIJ", 10);
    c.r[3] = ea_buf + 2; c.r[4] = ea_buf; c.r[5] = 6;
    fb_hle_memmove(&c);
    assert(std::memcmp(gc_mem + (ea_buf & 0x3fffffffu), "ABABCDEF", 8) == 0);
    assert(c.r[4] == ea_buf);
    c.r[3] = ea_buf; c.r[4] = ea_buf + 2; c.r[5] = 6;
    fb_hle_memmove(&c);
    assert(std::memcmp(gc_mem + (ea_buf & 0x3fffffffu), "ABCDEF", 6) == 0);
    assert(c.r[4] == ea_buf + 2 + 6 - 1);

    // 5. memset
    c.r[3] = ea_buf; c.r[4] = 0x5Au; c.r[5] = 16;
    fb_hle_memset(&c);
    assert(c.r[3] == ea_buf);
    for (int i = 0; i < 16; ++i) assert(gc_mem[(ea_buf & 0x3fffffffu) + i] == 0x5Au);

    // 6. PSMTXIdentity
    c.r[3] = ea_out;
    fb_hle_PSMTXIdentity(&c);
    gc_hle::load_mtx_neon(gc_mem + (ea_out & 0x3fffffffu), got);
    for (int i = 0; i < 12; ++i) assert(near_f(got[i], (i == 0 || i == 5 || i == 10) ? 1.f : 0.f));

    // 7. PSMTXMultVec & PSMTXMultVecSR (including aliasing src == dst)
    const std::uint32_t ea_v = 0x80030000u;
    const float m_vec[12] = { 2,0,0,10, 0,3,0,20, 0,0,4,30 };
    gc_hle::store_mtx_neon(gc_mem + (ea_a & 0x3fffffffu), m_vec);
    gc_hle::store_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 0, 1.f);
    gc_hle::store_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 4, 2.f);
    gc_hle::store_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 8, 3.f);
    c.r[3] = ea_a; c.r[4] = ea_v; c.r[5] = ea_v;
    fb_hle_PSMTXMultVec(&c);
    assert(near_f(gc_hle::load_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 0), 12.f));
    assert(near_f(gc_hle::load_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 4), 26.f));
    assert(near_f(gc_hle::load_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 8), 42.f));

    gc_hle::store_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 0, 1.f);
    gc_hle::store_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 4, 2.f);
    gc_hle::store_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 8, 3.f);
    c.r[3] = ea_a; c.r[4] = ea_v; c.r[5] = ea_v;
    fb_hle_PSMTXMultVecSR(&c);
    assert(near_f(gc_hle::load_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 0), 2.f));
    assert(near_f(gc_hle::load_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 4), 6.f));
    assert(near_f(gc_hle::load_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 8), 12.f));

    // 8. PSVECMag & PSVECNormalize
    gc_hle::store_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 0, 3.f);
    gc_hle::store_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 4, 4.f);
    gc_hle::store_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 8, 0.f);
    c.r[3] = ea_v;
    fb_hle_PSVECMag(&c);
    assert(near_f(float(c.f[1]), 5.f));
    c.r[3] = ea_v; c.r[4] = ea_v;
    fb_hle_PSVECNormalize(&c);
    assert(near_f(gc_hle::load_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 0), 0.6f));
    assert(near_f(gc_hle::load_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 4), 0.8f));
    assert(near_f(gc_hle::load_be_f32(gc_mem + (ea_v & 0x3fffffffu) + 8), 0.0f));

    assert(fb_native_hle_calls[0] == 3 && fb_native_hle_calls[1] == 2 &&
           fb_native_hle_calls[2] == 1 && fb_native_hle_calls[3] == 1 && fb_native_hle_calls[4] == 2 &&
           fb_native_hle_calls[5] == 1 && fb_native_hle_calls[6] == 1 && fb_native_hle_calls[7] == 1 &&
           fb_native_hle_calls[8] == 1 && fb_native_hle_calls[9] == 1 && fb_native_hle_calls[10] == 1);
    std::puts("PASS native-hle: 11 native HLE functions verified");
    return 0;
}
