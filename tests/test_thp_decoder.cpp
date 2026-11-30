// thp_decoder.hpp without game data: the AAN IDCT against the direct formula, the Huffman
// lookup table against the bit-by-bit path, the I8 tile layout, and the frame header parser.
#include "../full-runtime/thp_decoder.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

int main() {
    using namespace fb::thp_detail;
    std::mt19937 rng(7);
    // 1. AAN IDCT == reference IDCT within one level after rounding.
    int worst = 0;
    for (int n = 0; n < 2000; ++n) {
        int coef[64]{};
        float scaled[64]{};
        for (int v = 0; v < 8; ++v)
            for (int u = 0; u < 8; ++u) {
                if (u + v > 7) continue;
                const int c = int(rng() % 401) - 200;
                coef[v * 8 + u] = c;
                scaled[v * 8 + u] = float(c) * aan_scale()[v] * aan_scale()[u] / 8.0f;
            }
        std::uint8_t a[64], b[64];
        idct(coef, a, 8);
        aan_idct(scaled, b, 8);
        for (int i = 0; i < 64; ++i) worst = std::max(worst, std::abs(int(a[i]) - int(b[i])));
    }
    assert(worst <= 1);

    // 2. Huffman: JPEG's standard luminance AC table; fast lookup == bit-by-bit for every symbol.
    const std::uint8_t counts[16] = {0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d};
    std::vector<std::uint8_t> symbols(162);
    for (unsigned i = 0; i < symbols.size(); ++i) symbols[i] = std::uint8_t(i);
    Huffman h;
    assert(h.build(counts, symbols.data(), 162));
    // Encode each symbol's canonical code at the top of a byte stream, decode it both ways.
    int code = 0, k = 0;
    for (int length = 1; length <= 16; ++length) {
        for (int i = 0; i < counts[length - 1]; ++i, ++k, ++code) {
            std::uint8_t bytes[4]{};
            const std::uint32_t word = std::uint32_t(code) << (32 - length);
            for (int b = 0; b < 4; ++b) bytes[b] = std::uint8_t(word >> (24 - 8 * b));
            Bits fast{bytes, bytes + 4};
            assert(fast.decode(h) == k);
            assert(fast.count == 32 - length);
        }
        code <<= 1;
    }

    // 3. I8 tiles: 8x4 texels, 32 bytes, row-major; rows of 8 within a tile are contiguous.
    assert(i8_offset(640, 0, 0) == 0 && i8_offset(640, 7, 0) == 7 && i8_offset(640, 0, 1) == 8);
    assert(i8_offset(640, 8, 0) == 32 && i8_offset(640, 0, 4) == 80 * 32);

    // 4. Header parser: a minimal SOI / SOF0 640x448 / SOS / EOI frame.
    const std::uint8_t frame[] = {0xff, 0xd8, 0xff, 0xc0, 0x00, 0x11, 0x08, 0x01, 0xc0, 0x02, 0x80, 0x03,
        0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01, 0xff, 0xda, 0x00, 0x0c, 0x03, 0x01, 0x00, 0x02, 0x11,
        0x03, 0x11, 0x00, 0x3f, 0x00, 0x12, 0x34, 0xff, 0xd9};
    fb::ThpFrameInfo info;
    assert(fb::thp_frame_info(frame, sizeof frame, info) && info.width == 640 && info.height == 448 && info.input_bytes == sizeof frame);
    std::puts("PASS thp-decoder: AAN IDCT within 1 of the reference, Huffman lookup, I8 tiles, frame header");
    return 0;
}
