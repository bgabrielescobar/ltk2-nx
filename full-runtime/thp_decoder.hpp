// Native decoder for THP video frames (Nintendo GameCube SDK motion JPEG). Game-independent:
// any port whose game links the SDK THP library can route THPVideoDecode here (see thp_native.cpp).
//
// A THP video frame is a baseline JPEG: SOI, DQT, SOF0 with three components (Y sampled 2x2,
// U and V 1x1, so 4:2:0), DHT, SOS, Huffman-coded data, EOI. The decoder writes the three planes
// the SDK writes: 8-bit samples in the GX I8 texture layout (8x4 texel tiles, 32 bytes each, tiles
// row-major), Y at full size and U, V at half width and height, as THPPlayer draws them.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace fb {
struct ThpFrameInfo {
    unsigned width = 0, height = 0;
    std::size_t input_bytes = 0; // through EOI
};

namespace thp_detail {
inline unsigned be16(const std::uint8_t* p) { return unsigned(p[0]) << 8 | p[1]; }
constexpr std::uint8_t zigzag[64] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

struct Huffman {
    // Canonical table: for each code length, the first code and the index of its first symbol.
    std::array<int, 18> maxcode{}; std::array<int, 17> valptr{}, mincode{};
    std::array<std::uint8_t, 256> values{};
    bool present = false;
    bool build(const std::uint8_t* counts, const std::uint8_t* symbols, unsigned total) {
        if (total > 256) return false;
        std::memcpy(values.data(), symbols, total);
        int code = 0, k = 0;
        for (int length = 1; length <= 16; ++length) {
            valptr[length] = k; mincode[length] = code;
            code += counts[length - 1]; k += counts[length - 1];
            maxcode[length] = counts[length - 1] ? code - 1 : -1;
            code <<= 1;
        }
        maxcode[17] = 0x7fffffff;
        // Codes up to fast_bits long resolve with one lookup: (length << 8) | symbol, 0 = longer.
        fast.fill(0);
        code = 0; k = 0;
        for (int length = 1; length <= fast_bits; ++length) {
            for (int i = 0; i < counts[length - 1]; ++i, ++k, ++code) {
                const int shift = fast_bits - length;
                for (int fill = 0; fill < (1 << shift); ++fill)
                    fast[(code << shift) | fill] = std::uint16_t(length << 8 | values[k]);
            }
            code <<= 1;
        }
        present = true;
        return true;
    }
    static constexpr int fast_bits = 9;
    std::array<std::uint16_t, 1 << fast_bits> fast{};
};

struct Bits {
    const std::uint8_t* p; const std::uint8_t* end;
    std::uint32_t buffer = 0; int count = 0;
    // Unlike JPEG, THP scan data has no byte stuffing: an FF byte is data (the 0.8.25 dumps of
    // act_logo.thp hold FF 24, FF 7E, FF 00 ... inside the scan). The decoder stops after the
    // last MCU, not at a marker.
    void fill() {
        while (count <= 24) {
            const unsigned byte = p < end ? *p++ : 0;
            buffer |= std::uint32_t(byte) << (24 - count);
            count += 8;
        }
    }
    int bit() { if (count < 1) fill(); const int b = int(buffer >> 31); buffer <<= 1; --count; return b; }
    int bits(int n) {
        if (!n) return 0;
        if (count < n) fill();
        const int v = int(buffer >> (32 - n)); buffer <<= n; count -= n; return v;
    }
    int decode(const Huffman& h) {
        if (count < 16) fill();
        if (const unsigned entry = h.fast[buffer >> (32 - Huffman::fast_bits)]) {
            const int length = int(entry >> 8);
            buffer <<= length; count -= length;
            return int(entry & 0xff);
        }
        int code = 0;
        for (int length = 1; length <= 16; ++length) {
            code = (code << 1) | bit();
            if (code <= h.maxcode[length]) return h.values[h.valptr[length] + code - h.mincode[length]];
        }
        return -1;
    }
    static int extend(int v, int n) { return n && v < (1 << (n - 1)) ? v - (1 << n) + 1 : v; }
};

// 8x8 inverse DCT (separable, double precision reference form), level shift and clamp.
inline void idct(const int* in, std::uint8_t* out, int stride) {
    static const auto table = [] {
        std::array<double, 64> t{};
        for (int x = 0; x < 8; ++x)
            for (int u = 0; u < 8; ++u) t[x * 8 + u] = (u ? 1.0 : std::sqrt(0.5)) * std::cos((2 * x + 1) * u * 3.14159265358979323846 / 16) / 2;
        return t;
    }();
    double tmp[64];
    for (int y = 0; y < 8; ++y)
        for (int u = 0; u < 8; ++u) {
            double s = 0;
            for (int v = 0; v < 8; ++v) s += table[y * 8 + v] * in[v * 8 + u];
            tmp[y * 8 + u] = s;
        }
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            double s = 0;
            for (int u = 0; u < 8; ++u) s += table[x * 8 + u] * tmp[y * 8 + u];
            const int v = int(std::lround(s)) + 128;
            out[y * stride + x] = std::uint8_t(std::clamp(v, 0, 255));
        }
}
// AAN scale factors: coefficient (v, u) is dequantized with q * aan[v] * aan[u] / 8 so that
// aan_idct needs 5 multiplies per 8 points (checked against idct within 1e-6 by the unit test).
inline const std::array<float, 8>& aan_scale() {
    static const std::array<float, 8> s = [] {
        std::array<float, 8> v{};
        v[0] = 1.0f;
        for (int k = 1; k < 8; ++k) v[k] = float(std::cos(k * 3.14159265358979323846 / 16) * std::sqrt(2.0));
        return v;
    }();
    return s;
}
inline void aan_1d(const float* d, int step, float* o, int out_step) {
    float tmp0 = d[0], tmp1 = d[2 * step], tmp2 = d[4 * step], tmp3 = d[6 * step];
    float tmp10 = tmp0 + tmp2, tmp11 = tmp0 - tmp2;
    float tmp13 = tmp1 + tmp3, tmp12 = (tmp1 - tmp3) * 1.414213562f - tmp13;
    tmp0 = tmp10 + tmp13; tmp3 = tmp10 - tmp13; tmp1 = tmp11 + tmp12; tmp2 = tmp11 - tmp12;
    float tmp4 = d[step], tmp5 = d[3 * step], tmp6 = d[5 * step], tmp7 = d[7 * step];
    const float z13 = tmp6 + tmp5, z10 = tmp6 - tmp5, z11 = tmp4 + tmp7, z12 = tmp4 - tmp7;
    tmp7 = z11 + z13;
    tmp11 = (z11 - z13) * 1.414213562f;
    const float z5 = (z10 + z12) * 1.847759065f;
    tmp10 = z5 - z12 * 1.082392200f;
    tmp12 = z5 - z10 * 2.613125930f;
    tmp6 = tmp12 - tmp7; tmp5 = tmp11 - tmp6; tmp4 = tmp10 - tmp5;
    o[0] = tmp0 + tmp7; o[7 * out_step] = tmp0 - tmp7; o[out_step] = tmp1 + tmp6; o[6 * out_step] = tmp1 - tmp6;
    o[2 * out_step] = tmp2 + tmp5; o[5 * out_step] = tmp2 - tmp5; o[3 * out_step] = tmp3 + tmp4; o[4 * out_step] = tmp3 - tmp4;
}
// in: AAN-prescaled coefficients in natural order; out: 8x8 samples with level shift and clamp.
inline void aan_idct(const float* in, std::uint8_t* out, int stride) {
    float columns[64], rows[8];
    for (int u = 0; u < 8; ++u) aan_1d(in + u, 8, columns + u, 8);   // columns[y * 8 + u]
    for (int y = 0; y < 8; ++y) {
        aan_1d(columns + y * 8, 1, rows, 1);
        for (int x = 0; x < 8; ++x) {
            // Round half away from zero, as std::lround and the SDK decoder do (DC-only blocks land
            // on .5: half up made 2/3 of a black frame differ by 1), without lround's libm call per
            // sample, which was most of the decode time.
            const float r = rows[x];
            const int v = int(r + (r >= 0.0f ? 0.5f : -0.5f)) + 128;
            out[y * stride + x] = std::uint8_t(v < 0 ? 0 : v > 255 ? 255 : v);
        }
    }
}
// Linear (x, y) of a plane of the given width into its GX I8 tiled offset.
inline std::size_t i8_offset(unsigned width, unsigned x, unsigned y) {
    return (std::size_t(y / 4) * (width / 8) + x / 8) * 32 + (y % 4) * 8 + x % 8;
}
} // namespace thp_detail

// Size and length of the frame at data; false when it is not a THP/JPEG frame this decoder handles.
inline bool thp_frame_info(const std::uint8_t* data, std::size_t size, ThpFrameInfo& info) {
    using namespace thp_detail;
    if (size < 4 || data[0] != 0xff || data[1] != 0xd8) return false;
    std::size_t at = 2;
    bool sof = false;
    while (at + 4 <= size) {
        if (data[at] != 0xff) return false;
        const unsigned marker = data[at + 1];
        if (marker == 0xff) { ++at; continue; }
        const unsigned length = be16(data + at + 2);
        if (marker == 0xc0) {
            if (at + 9 > size) return false;
            info.height = be16(data + at + 5); info.width = be16(data + at + 7);
            sof = true;
        }
        if (marker == 0xda) {
            // Entropy data runs to EOI. THP does not stuff FF bytes, so this length (used only to
            // dump frames) can stop early at an FF D9 inside the data; decoding reads by MCU count.
            std::size_t p = at + 2 + length;
            while (p + 1 < size && !(data[p] == 0xff && data[p + 1] == 0xd9)) ++p;
            if (p + 1 >= size) return false;
            info.input_bytes = p + 2;
            return sof && info.width && info.height && info.width % 16 == 0 && info.height % 16 == 0 && info.width <= 1024 && info.height <= 1024;
        }
        at += 2 + length;
    }
    return false;
}

// Decodes the frame into the three I8-tiled planes; false (nothing defined written) on bad data.
inline bool thp_decode(const std::uint8_t* data, std::size_t size, const ThpFrameInfo& info,
                       std::uint8_t* out_y, std::uint8_t* out_u, std::uint8_t* out_v) {
    using namespace thp_detail;
    std::array<std::array<std::uint16_t, 64>, 4> quant{};
    std::array<Huffman, 4> dc{}, ac{};
    struct Component { unsigned id = 0, h = 1, v = 1, tq = 0, td = 0, ta = 0; int pred = 0; };
    std::array<Component, 3> comp{};
    unsigned ncomp = 0;
    std::size_t at = 2;
    const std::uint8_t* scan = nullptr;
    while (at + 4 <= info.input_bytes) {
        const unsigned marker = data[at + 1];
        const unsigned length = be16(data + at + 2);
        const std::uint8_t* seg = data + at + 4;
        const std::uint8_t* seg_end = data + at + 2 + length;
        if (seg_end > data + size) return false;
        if (marker == 0xdb) {
            for (const std::uint8_t* q = seg; q < seg_end;) {
                const unsigned pq = *q >> 4, tq = *q & 3; ++q;
                for (unsigned i = 0; i < 64; ++i) { quant[tq][zigzag[i]] = pq ? std::uint16_t(be16(q + 2 * i)) : q[i]; }
                q += pq ? 128 : 64;
            }
        } else if (marker == 0xc0) {
            ncomp = seg[5];
            if (ncomp != 3) return false;
            for (unsigned i = 0; i < 3; ++i) {
                comp[i].id = seg[6 + 3 * i]; comp[i].h = seg[7 + 3 * i] >> 4; comp[i].v = seg[7 + 3 * i] & 15; comp[i].tq = seg[8 + 3 * i] & 3;
            }
            if (comp[0].h != 2 || comp[0].v != 2 || comp[1].h != 1 || comp[1].v != 1 || comp[2].h != 1 || comp[2].v != 1) return false;
        } else if (marker == 0xc4) {
            for (const std::uint8_t* q = seg; q < seg_end;) {
                const unsigned tc = *q >> 4, th = *q & 3;
                unsigned total = 0; for (unsigned i = 0; i < 16; ++i) total += q[1 + i];
                if (!(tc ? ac : dc)[th].build(q + 1, q + 17, total)) return false;
                q += 17 + total;
            }
        } else if (marker == 0xda) {
            const unsigned ns = seg[0];
            if (ns != 3) return false;
            for (unsigned i = 0; i < 3; ++i) {
                const unsigned id = seg[1 + 2 * i];
                for (auto& c : comp) if (c.id == id) { c.td = seg[2 + 2 * i] >> 4; c.ta = seg[2 + 2 * i] & 15; }
            }
            scan = seg_end;
            break;
        }
        at += 2 + length;
    }
    if (!scan || !ncomp) return false;
    Bits bits{scan, data + size};
    const unsigned mcu_x = info.width / 16, mcu_y = info.height / 16, cw = info.width / 2;
    // Dequantization folded into the AAN prescale (float), one table per quantization table.
    std::array<std::array<float, 64>, 4> scaled{};
    for (unsigned t = 0; t < 4; ++t)
        for (unsigned k = 0; k < 64; ++k) scaled[t][k] = float(quant[t][k]) * aan_scale()[k / 8] * aan_scale()[k % 8] / 8.0f;
    float block[64];
    std::uint8_t pixels[64];
    auto decode_block = [&](Component& c) -> bool {
        std::fill(std::begin(block), std::end(block), 0.0f);
        const int t = bits.decode(dc[c.td]);
        if (t < 0) return false;
        c.pred += Bits::extend(bits.bits(t), t);
        const auto& q = scaled[c.tq];
        block[0] = float(c.pred) * q[0];
        for (int k = 1; k < 64;) {
            const int rs = bits.decode(ac[c.ta]);
            if (rs < 0) return false;
            const int r = rs >> 4, s = rs & 15;
            if (!s) { if (r != 15) break; k += 16; continue; }
            k += r;
            if (k > 63) return false;
            const int z = zigzag[k];
            block[z] = float(Bits::extend(bits.bits(s), s)) * q[z];
            ++k;
        }
        aan_idct(block, pixels, 8);
        return true;
    };
    // An 8-sample row of a block is contiguous in an I8 tile (tiles are 8 texels wide).
    auto store = [](std::uint8_t* plane, unsigned width, unsigned x0, unsigned y0, const std::uint8_t* px) {
        for (unsigned y = 0; y < 8; ++y) std::memcpy(plane + i8_offset(width, x0, y0 + y), px + y * 8, 8);
    };
    for (unsigned my = 0; my < mcu_y; ++my)
        for (unsigned mx = 0; mx < mcu_x; ++mx) {
            for (unsigned b = 0; b < 4; ++b) {
                if (!decode_block(comp[0])) return false;
                store(out_y, info.width, mx * 16 + (b & 1) * 8, my * 16 + (b >> 1) * 8, pixels);
            }
            if (!decode_block(comp[1])) return false;
            store(out_u, cw, mx * 8, my * 8, pixels);
            if (!decode_block(comp[2])) return false;
            store(out_v, cw, mx * 8, my * 8, pixels);
        }
    return true;
}
} // namespace fb
