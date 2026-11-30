#include "gcrt/runtime.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace gcrt {
[[noreturn]] void fatal(const char*, ...) { throw std::out_of_range("expected guest range rejection"); }
}
extern "C" {
gc_gather gc_gp{};
void gc_gather_burst() { std::abort(); }
uint8_t gc_io_read8(uint32_t) { std::abort(); }
uint16_t gc_io_read16(uint32_t) { std::abort(); }
uint32_t gc_io_read32(uint32_t) { std::abort(); }
void gc_io_write8(uint32_t, uint8_t) { std::abort(); }
void gc_io_write16(uint32_t, uint16_t) { std::abort(); }
void gc_io_write32(uint32_t, uint32_t) { std::abort(); }
void gc_io_write64(uint32_t, uint64_t) { std::abort(); }
}
int main() {
    assert(gcrt::memory_init());
    for (uint32_t alias : {0u, 0x80000000u, 0xc0000000u}) {
        gc_st64(gc_mem, alias + 16, 0x0123456789abcdefull);
        assert(gc_ld64(gc_mem, 0x80000010) == 0x0123456789abcdefull);
        assert(gc_ld32(gc_mem, 0xc0000010) == 0x01234567);
        assert(gc_ld16(gc_mem, 0x10) == 0x0123);
        assert(gc_ld8(gc_mem, 0x11) == 0x23);
        gc_st16(gc_mem, alias + 20, 0xaabb);
        gc_st8(gc_mem, alias + 22, 0xcc);
        assert(gc_mem[20] == 0xaa && gc_mem[21] == 0xbb && gc_mem[22] == 0xcc);
        gc_st32(gc_mem, alias + 0x17ffffc, 0x76543210);
        assert(gc_ld32(gc_mem, 0xc17ffffc) == 0x76543210);
        try { gc_st64(gc_mem, alias + 0x17ffffc, 1); assert(false); } catch (const std::out_of_range&) {}
        assert(gc_ld32(gc_mem, 0x817ffffc) == 0x76543210);
    }
    gc_st64(gc_mem, 0xe000fff8, 0x9988776655443322ull);
    assert(gc_ld64(gc_mem, 0xe000fff8) == 0x9988776655443322ull);
    try { gc_st64(gc_mem, 0xe000fffc, 0); assert(false); } catch (const std::out_of_range&) {}
    for (uint32_t bad : {0x1800000u, 0x40000000u, 0x7fffffffu, 0x81800000u, 0xc1800000u, 0xe0010000u, 0xffffffffu}) {
        try { fb_guest_pointer(gc_mem, bad, 1); assert(false); } catch (const std::out_of_range&) {}
    }
    assert(gcrt::host(0x80000010) == gcrt::host(0xc0000010));
    assert(gcrt::phys(16) == gcrt::host(0x80000010));
    assert(gcrt::ram_range_generation(0, 4096) == 0);
    std::free(gc_mem); std::free(fb_locked_cache); std::free(gcrt::aram());
    std::puts("PASS: portable MEM1 aliases, byte order, locked-cache, complete-access bounds, unknown generation");
}
