// The hook where the game makes its time step: a stand-in with the same instructions, and frames of uneven length.
#include "../platform/os/os.h"
#include "../runtime/src/even_time.c"
#include <assert.h>

static int g_off, g_rate;
int bg3_ab_off(const char *name) { return !strcmp(name, "time") && g_off; }
int bg3_buffer_rate(void) { return g_rate; }
static uint64_t g_code, g_stack[16];
static struct { uint8_t before[0xf8]; int64_t look[4]; } g_app;
static int64_t g_real = 1789000000ll * 1000000 + 990000; // close to a full second

static int64_t frame(int64_t us) { // the step the game gets for a frame of so many microseconds
    memcpy(g_app.look + 2, g_app.look, 16);
    g_real += us, g_app.look[0] = g_real / 1000000, g_app.look[1] = g_real % 1000000;
    register uint64_t x0 __asm__("x0") = 0, x1 __asm__("x1") = 1, x2 __asm__("x2") = 2, x3 __asm__("x3") = (uint64_t)(uintptr_t)&g_app, x4 __asm__("x4") = (uint64_t)(uintptr_t)(g_stack + 16);
    register uint64_t x5 __asm__("x5") = 5, x6 __asm__("x6") = 6, x7 __asm__("x7") = 7, x8 __asm__("x8") = 8, x9 __asm__("x9") = g_code, x10 __asm__("x10") = 10, x11 __asm__("x11") = 11;
    register uint64_t x12 __asm__("x12") = 12, x13 __asm__("x13") = 13, x14 __asm__("x14") = 14, x15 __asm__("x15") = 15;
    __asm__ volatile("blr x9" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7), "+r"(x8), "+r"(x9), "+r"(x10), "+r"(x11), "+r"(x12), "+r"(x13), "+r"(x14), "+r"(x15)
                     :: "x16", "x17", "x22", "x23", "x30", "cc", "memory", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26",
                        "v27", "v28", "v29", "v30", "v31");
    const uint64_t s = x0, u = x1, kept[] = {x2, x5, x6, x7, x8, x10, x11, x12, x13, x14, x15}, want[] = {2, 5, 6, 7, 8, 10, 11, 12, 13, 14, 15};
    assert(x3 == (uint64_t)(uintptr_t)&g_app && x4 == (uint64_t)(uintptr_t)(g_stack + 16) && x9 == g_code && !memcmp(kept, want, sizeof want));
    assert(g_app.look[1] >= 0 && g_app.look[1] < 1000000);
    return (int64_t)s * 1000000 + (int64_t)u;
}
static int64_t apart(void) { return llabs(g_real - g_app.look[0] * 1000000 - g_app.look[1]); }
int main(void) {
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    Fn *f = (Fn *)(meta + HEADER);
    f[0] = (Fn){STEP - 0x100, 0, 0}, f[1] = (Fn){STEP, 0x100, 0};
    OsCode code;
    assert(!os_code_alloc(&code, 0x4000));
    uint32_t *w = (uint32_t *)(void *)(code.rw + 0x100);
    const uint64_t at = (uint64_t)(uintptr_t)code.exec;
    for (int i = 0; i < AT_LOOK / 4; i++) w[i] = 0xd503201f; // nop
    w[AT_LOOK / 4 + 6] = 0xd65f03c0; // ret, with the difference in x0 and x1
    assert(!bg3_even_time_code(meta, 2, code.rw, 0x4000, at)); // nobody asked for it
    setenv("BG3_EVEN_TIME", "1", 1), setenv("BG3_SHOWN_LOG", "1", 1);
    assert(!bg3_even_time_code(meta, 2, code.rw, 0x4000, at)); // something else is there
    memcpy(w + AT_LOOK / 4, look_code, sizeof look_code);
    assert(bg3_even_time_code(meta, 2, code.rw, 0x4000, at) && !os_code_seal(&code));
    g_code = at + 0x100;
    g_app.look[0] = g_real / 1000000, g_app.look[1] = g_real % 1000000;
    // Nobody holds the rate: the real time
    assert(frame(40000) == 40000 && frame(26000) == 26000 && !apart());
    // Long and short ones in turns look the same, and the game's clock stays with the real one
    g_rate = 30;
    int64_t least = 1 << 30, most = 0;
    for (int i = 0; i < 1000; i++) {
        const int64_t s = frame(i % 2 ? 40333 : 26333);
        if (i > 50) least = s < least ? s : least, most = s > most ? s : most;
    }
    assert(most - least < 1500 && least > 32000 && most < 35000 && apart() < 10000);
    // Too slow for long: the real steps, never further away than allowed
    for (int i = 0; i < 100; i++) frame(50000), assert(apart() <= FURTHEST);
    assert(frame(50000) == 50000);
    // One very long frame: the game may limit that itself
    assert(frame(700000) >= 640000 && apart() <= FURTHEST);
    // Many short ones: never ahead by more than allowed, and always forward
    for (int i = 0; i < 100; i++) assert(frame(2000) >= 1000 && apart() <= FURTHEST);
    // The game's own in turns: forward too, and real again after that
    g_off = 1;
    for (int i = 0; i < 80; i++) assert(frame(2000) >= 1000);
    assert(frame(33000) == 33000 && !apart());
    puts("ok");
}
