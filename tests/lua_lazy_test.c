// The check in the game's collector: a stand-in for the function, with the same instructions in the same places, tells which way
// it went.
#include <stdlib.h>
#include "../platform/os/os.h"
#include "../platform/os/pages.h"
#include "../runtime/src/lua_lazy.c"
#include <assert.h>

uint64_t g_bg3_moved;
static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "lua") && g_off; }

static uint64_t g_fn;
static int went(void *object) { // 1: it collects, 2: it left at once
    register void *x7 __asm__("x7") = object;
    register uint64_t x9 __asm__("x9") = g_fn, x3 __asm__("x3") = 0, x0 __asm__("x0") = 0;
    register uint64_t x1 __asm__("x1") = 5;
    __asm__ volatile("blr x9" : "+r"(x9), "+r"(x7), "+r"(x3), "+r"(x0), "+r"(x1) : : "x16", "x17", "x22", "x23", "x30", "cc", "memory");
    if (x9 == 1) assert(x3 == (uint64_t)(uintptr_t)object && x0 == 0x8000000000000001 && (uint32_t)x1 == 0); // as the four instructions leave it
    return (int)x9;
}
int main(void) {
    setenv("BG3_LUA_LAZY", "1", 1); // off by default
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{0x140001000, 0, 0}, {ORDER, 0x40, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    OsCode code;
    assert(!os_code_alloc(&code, 0x4000));
    uint32_t *w = (uint32_t *)(void *)((uint8_t *)code.rw + 0x40);
    for (int i = 0; i < 0x500 / 4; i++) w[i] = 0xd503201f; // nop
    assert(!bg3_lua_lazy_code(meta, 2, code.rw, 0x4000, (uint64_t)(uintptr_t)code.exec)); // something else is there
    assert(w[AT / 4] == 0xd503201f);
    memcpy(w + AT / 4, start, sizeof start);
    w[BACK / 4] = 0xd2800029, w[BACK / 4 + 1] = 0xd65f03c0; // mov x9, #1; ret
    w[END / 4] = end, w[END / 4 + 1] = 0xd100a084;          // and back
    w[END / 4 + 2] = 0xd2800049, w[END / 4 + 3] = 0xd65f03c0;
    assert(bg3_lua_lazy_code(meta, 2, code.rw, 0x4000, (uint64_t)(uintptr_t)code.exec));
    assert(!os_code_seal(&code));
    g_fn = (uint64_t)(uintptr_t)code.exec + 0x40;

    static uint64_t g[32], state[8], theirs[8], object[8];
    object[4] = (uint64_t)(uintptr_t)theirs, theirs[6] = (uint64_t)(uintptr_t)state, state[3] = (uint64_t)(uintptr_t)g;
    uint8_t *phase = (uint8_t *)g + 0x55;
    g[2] = 3000, g[3] = (uint64_t)-2000, g[5] = 1000, *phase = 7; // holds 1000, as after the last round
    assert(went(object) == 2);
    g[3] = (uint64_t)-1501;
    assert(went(object) == 2);
    g[3] = (uint64_t)-1500; // half as much again
    assert(went(object) == 1);
    g[3] = (uint64_t)-2000, *phase = 3; // a round is under way
    assert(went(object) == 1);
    *phase = 7, g_off = 1, bg3_lua_frame();
    assert(went(object) == 1);
    g_off = 0, bg3_lua_frame();
    int collected = 0;
    for (int i = 0; i < 1024; i++) collected += went(object) == 1;
    assert(collected == 2);
    puts("ok");
}
