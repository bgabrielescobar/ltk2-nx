#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void gcrt_fiber_switch(void**, void*);
extern void gcrt_fiber_start(void);
extern int gcrt_setjmp(void*) __attribute__((returns_twice));
extern void gcrt_longjmp(void*) __attribute__((noreturn));
static void *parent_sp, *child_sp;
static volatile unsigned phase;

void gcrt_fiber_main(void* argument) {
    assert(argument == (void*)(uintptr_t)0x12345678);
    uint64_t resume[22] = {0};
    if (gcrt_setjmp(resume) == 0) {
        phase = 1;
        gcrt_longjmp(resume);
    }
    assert(phase == 1);
    phase = 2;
    gcrt_fiber_switch(&child_sp, parent_sp);
    assert(phase == 3);
    phase = 4;
    gcrt_fiber_switch(&child_sp, parent_sp);
    abort();
}

int main(void) {
    uint8_t* stack = aligned_alloc(16, 65536);
    assert(stack);
    uint64_t* frame = (uint64_t*)(stack + 65536 - 64);
    memset(frame, 0, 64);
    frame[3] = 0x12345678;
    frame[6] = (uintptr_t)&gcrt_fiber_start;
    child_sp = frame;
    gcrt_fiber_switch(&parent_sp, child_sp);
    assert(phase == 2);
    phase = 3;
    gcrt_fiber_switch(&parent_sp, child_sp);
    assert(phase == 4);
    free(stack);
    puts("PASS: host fiber yield/resume, argument, nested setjmp/longjmp");
}
