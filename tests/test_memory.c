#include "mem1.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put32(uint8_t *p, uint32_t x) { p[0]=x>>24; p[1]=x>>16; p[2]=x>>8; p[3]=x; }

int main(int argc, char **argv) {
    fb_mem1 mem = {malloc(FB_MEM1_SIZE), FB_MEM1_SIZE};
    assert(mem.bytes);
    memset(mem.bytes, 0xA5, mem.size);
    uint8_t *physical = fb_mem1_pointer(&mem, 0x3100, 4);
    assert(physical == fb_mem1_pointer(&mem, 0x80003100, 4));
    assert(physical == fb_mem1_pointer(&mem, 0xC0003100, 4));
    assert(fb_mem1_pointer(&mem, 0x817FFFFF, 1));
    assert(!fb_mem1_pointer(&mem, 0x817FFFFF, 2));
    assert(!fb_mem1_pointer(&mem, 0x81800000, 1));
    assert(!fb_mem1_pointer(&mem, 0xCC008000, 4));
    assert(!fb_mem1_pointer(&mem, 0xE0000000, 4));
    assert(!fb_mem1_pointer(&mem, 0x80000000, (size_t)-1));
    uint8_t image[0x110] = {0};
    put32(image, 0x100); put32(image+0x48, 0x80003100);
    put32(image+0x90, 0x10); put32(image+0xE0, 0x80003100);
    put32(image+0xD8, 0x80003108); put32(image+0xDC, 0x20);
    memset(image+0x100, 0x42, 0x10);
    uint32_t entry = 0;
    assert(fb_dol_load(&mem, image, sizeof(image)-1, &entry) == FB_DOL_BAD_SECTION);
    assert(mem.bytes[0x3100] == 0xA5); /* rejected load is transactional */
    assert(fb_dol_load(&mem, image, sizeof(image), &entry) == FB_DOL_OK);
    assert(entry == 0x80003100 && !memcmp(physical, image+0x100, 0x10));
    assert(mem.bytes[0x3110] == 0 && mem.bytes[0x3127] == 0);
    assert(mem.bytes[0x3128] == 0xA5);
    put32(image+4, 0x100); put32(image+0x4C, 0x80003100); put32(image+0x94, 4);
    assert(fb_dol_load(&mem, image, sizeof(image), &entry) == FB_DOL_OVERLAP);
    if (argc == 2) {
        FILE *f = fopen(argv[1], "rb"); assert(f);
        assert(!fseek(f, 0, SEEK_END)); long size = ftell(f); assert(size >= 0);
        rewind(f); uint8_t *original = malloc((size_t)size); assert(original);
        assert(fread(original, 1, (size_t)size, f) == (size_t)size); fclose(f);
        assert(fb_dol_load(&mem, original, (size_t)size, &entry) == FB_DOL_OK);
        assert(entry == 0x80003140);
        assert(!memcmp(fb_mem1_pointer(&mem, entry, 4), original+0x140, 4));
        printf("PASS: original DOL loaded into MEM1; entry %08x (not executed)\n", entry);
        free(original);
    }
    free(mem.bytes);
    puts("PASS: MEM1 aliases, bounds, MMIO rejection, DOL validation and BSS holes");
    return 0;
}
