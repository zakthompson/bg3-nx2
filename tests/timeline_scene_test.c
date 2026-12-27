// The way for a scene that isn't there: a stand-in with the same instructions at the same places.
#include "../platform/os/os.h"
#include "../runtime/src/timeline_scene.c"
#include <assert.h>

static uint64_t g_code, g_stack[80];
static uint64_t run(uint64_t found, uint64_t w1, uint64_t *kept) { // x0 at the end: 1 found, 2 without
    g_stack[9] = 0x99, g_stack[3] = 0x33;
    register uint64_t x4 __asm__("x4") = (uint64_t)(uintptr_t)g_stack, x9 __asm__("x9") = g_code, x2 __asm__("x2") = found, x1 __asm__("x1") = w1, x0 __asm__("x0") = 0;
    register uint64_t x3 __asm__("x3") = 3, x13 __asm__("x13") = 13, x12 __asm__("x12") = 12, x5 __asm__("x5") = 5, x15 __asm__("x15") = 15;
    register double d9 __asm__("d9") = 9.5;
    __asm__ volatile("blr x9" : "+r"(x4), "+r"(x9), "+r"(x2), "+r"(x1), "+r"(x0), "+r"(x3), "+r"(x13), "+r"(x12), "+r"(x5), "+r"(x15), "+w"(d9)
                     :: "x16", "x17", "x22", "x23", "x27", "x28", "x30", "cc", "memory");
    assert(x4 == (uint64_t)(uintptr_t)g_stack && x3 == 3 && x13 == 13 && x12 == 12 && x1 == w1 && d9 == 9.5);
    *kept = x5;
    return x0;
}
int main(void) {
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{0x140001000, 0, 0}, {SYSTEM, 0x40, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    enum { SIZE = 0x8000 };
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    uint8_t *w = (uint8_t *)code.rw + 0x40;
    const uint32_t nop = 0xd503201f, ret = 0xd65f03c0;
    for (int i = 0; i < 0x7000; i += 4) memcpy(w + i, &nop, 4);
    for (size_t k = 0; k < sizeof form / sizeof *form; k++) {
        assert(!bg3_timeline_scene_code(meta, 2, code.rw, SIZE, (uint64_t)(uintptr_t)code.exec));
        memcpy(w + form[k].at, form[k].is, form[k].n * 4);
    }
    uint32_t was, is;
    memcpy(&was, w + FOUND + 4, 4);
    setenv("BG3_TIMELINE_SCENE", "0", 1);
    assert(!bg3_timeline_scene_code(meta, 2, code.rw, SIZE, 0));
    unsetenv("BG3_TIMELINE_SCENE");
    assert(!bg3_timeline_scene_code(meta, 1, code.rw, SIZE, 0) && !bg3_timeline_scene_code(meta, 2, code.rw, 0x40 + SPARE, 0));
    memcpy(&is, w + FOUND + 4, 4);
    assert(is == was); // nothing has been changed until here
    // Found: x0 = 1. Without: as the game does, x0 and x5 from the stack; then the end.
    const uint32_t found[] = {0xd2800020 /* mov x0, #1 */, ret};
    memcpy(w + FOUND + 8, found, sizeof found), memcpy(w + WITHOUT + 8, &ret, 4);
    assert(bg3_timeline_scene_code(meta, 2, code.rw, SIZE, (uint64_t)(uintptr_t)code.exec));
    assert(!os_code_seal(&code));
    g_code = (uint64_t)(uintptr_t)code.exec + 0x40 + FOUND;
    uint64_t kept;
    assert(run(0x1000, 0x35800021, &kept) == 1 && kept == 5);
    for (int i = 0; i < 5; i++) assert(run(0, 0x35800021, &kept) == 0x99 && kept == 0x33);
    // 2: every scene is taken for missing
    OsCode again;
    assert(!os_code_alloc(&again, SIZE));
    w = (uint8_t *)again.rw + 0x40;
    for (size_t k = 0; k < sizeof form / sizeof *form; k++) memcpy(w + form[k].at, form[k].is, form[k].n * 4);
    memcpy(w + FOUND + 8, found, sizeof found), memcpy(w + WITHOUT + 8, &ret, 4);
    setenv("BG3_TIMELINE_SCENE", "2", 1);
    assert(bg3_timeline_scene_code(meta, 2, again.rw, SIZE, (uint64_t)(uintptr_t)again.exec) && !os_code_seal(&again));
    g_code = (uint64_t)(uintptr_t)again.exec + 0x40 + FOUND;
    assert(run(0x1000, 0x35800021, &kept) == 0x99 && kept == 0x33);
    puts("ok");
}
