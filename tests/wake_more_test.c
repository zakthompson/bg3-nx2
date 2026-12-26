// How many of the game's workers are let run (wake_more.c): with jobs in the queue besides those that run already, never more than there are.
#include "../runtime/src/wake_more.c"
#include "../platform/os/os.h"
#undef NDEBUG
#include <assert.h>

static int g_ab_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "wake") && g_ab_off; }
static int64_t run(uint64_t code, int workers, int jobs, uint16_t running) { // how many; -1: behind the loop
    static uint8_t object[0x200];
    memcpy(object + 0x168, &running, 2);
    register int64_t w0 __asm__("x0") = workers;
    register int64_t w15 __asm__("x15") = jobs;
    register uint64_t x3 __asm__("x3") = (uint64_t)(uintptr_t)object;
    register int64_t x14 __asm__("x14") = 99;
    register int64_t x12 __asm__("x12") = 7;
    register uint64_t x9 __asm__("x9") = code;
    __asm__ volatile("blr x9" : "+r"(w0), "+r"(w15), "+r"(x3), "+r"(x14), "+r"(x12), "+r"(x9) : : "x10", "x16", "x17", "x22", "x23", "x30", "v16", "cc", "memory");
    assert(w0 == 1 || w0 == 2);
    if (w0 == 2) return assert(x14 == 99 && x12 == 7), -1;
    return assert(!x12 && w15 == jobs && x3 == (uint64_t)(uintptr_t)object), x14;
}
int main(void) {
    enum { SIZE = 0x4000, OFF = 0x100 };
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{0x140001000, 0, 0}, {FN, OFF, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    memset(code.rw, 0, SIZE);
    const uint64_t at = (uint64_t)(uintptr_t)code.exec;
    assert(!bg3_wake_more_code(meta, 2, code.rw, SIZE, at)); // nobody asked for it
    setenv("BG3_WAKE_MORE", "1", 1);
    assert(!bg3_wake_more_code(meta, 2, code.rw, SIZE, at)); // something else is there
    memcpy(code.rw + OFF + AT, is, 16);
    assert(!bg3_wake_more_code(meta, 1, code.rw, SIZE, at));
    const uint32_t on[2] = {0x52800020 /* mov w0, #1 */, 0xd65f03c0}, behind[2] = {0x52800040 /* mov w0, #2 */, 0xd65f03c0};
    memcpy(code.rw + OFF + GO_ON, on, 8), memcpy(code.rw + OFF + BEHIND, behind, 8);
    assert(bg3_wake_more_code(meta, 2, code.rw, SIZE, at) && !os_code_seal(&code));
    const uint64_t fn = at + OFF + AT;
    assert(run(fn, 0, 0, 0) == -1);
    assert(run(fn, 4, 0, 0) == 0 && run(fn, 4, 0, 0xf) == 0); // no job: all may sleep
    assert(run(fn, 4, 1, 0) == 1 && run(fn, 4, 3, 0) == 3 && !bg3_wake_count);
    assert(run(fn, 4, 1, 1) == 2 && run(fn, 4, 1, 3) == 3 && run(fn, 4, 1, 7) == 4 && run(fn, 4, 1, 0xf) == 4 && run(fn, 4, 4, 0xf) == 4 && run(fn, 4, 2, 1) == 3);
    assert(run(fn, 16, 1, 0xff) == 9 && run(fn, 16, 3, 0x7fff) == 16 && bg3_wake_count == 8);
    g_ab_off = 1, bg3_wake_more_frame(), assert(run(fn, 4, 1, 1) == 1 && run(fn, 0, 0, 1) == -1);
    g_ab_off = 0, bg3_wake_more_frame(), assert(run(fn, 4, 1, 1) == 2);
    puts("ok");
}
