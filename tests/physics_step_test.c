// The physics' job with fewer and longer steps: a stand-in with the same instructions at the three places.
#include "../platform/os/os.h"
#include "../runtime/src/physics_step.c"
#include <assert.h>
#include <math.h>

static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "physics") && g_off; }
static uint64_t g_code, g_stack[64] __attribute__((aligned(16)));
static const float SIXTIETH = 1.0f / 60;
typedef struct { uint32_t made; float written, way, length; } Out; // steps, and the length on the stack and as the two places load it
static Out run(int fit) {
    memset(g_stack, 0x55, sizeof g_stack);
    register uint64_t x4 __asm__("x4") = (uint64_t)(uintptr_t)g_stack, x9 __asm__("x9") = g_code, x3 __asm__("x3") = (uint32_t)fit, x7 __asm__("x7") = 7;
    register uint64_t x0 __asm__("x0") = 3, x1 __asm__("x1") = 1, x12 __asm__("x12") = 12, x28 __asm__("x28") = 0;
    register float s1 __asm__("s1") = 0, s2 __asm__("s2") = 0;
    __asm__ volatile("blr x9" : "+r"(x4), "+r"(x9), "+r"(x3), "+r"(x7), "+r"(x0), "+r"(x1), "+r"(x12), "+r"(x28), "=w"(s1), "=w"(s2)
                     :: "x2", "x6", "x15", "x16", "x17", "x22", "x23", "x27", "x30", "v0", "v16", "v17", "cc", "memory");
    assert(x4 == (uint64_t)(uintptr_t)g_stack && (int)x3 == fit && x7 == 7 && x1 == 1 && x12 == 12 && x28 == 7);
    Out o = {.way = s1, .length = s2};
    memcpy(&o.made, (uint8_t *)g_stack + 44, 4), memcpy(&o.written, (uint8_t *)g_stack + 0x1a0, 4);
    for (uint32_t i = 0; i < sizeof g_stack / 4; i++) if (i != 11 && i != 0x1a0 / 4) assert(((uint32_t *)(void *)g_stack)[i] == 0x55555555);
    return o;
}
int main(void) {
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{0x140001000, 0, 0}, {STEPS, 0x40, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    enum { SIZE = 0x4000 };
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    uint8_t *w = (uint8_t *)code.rw + 0x40;
    const uint64_t at = (uint64_t)(uintptr_t)code.exec;
    const uint32_t nop = 0xd503201f;
    for (int i = 0; i < 0x400 / 4; i++) memcpy(w + i * 4, &nop, 4);
#define CODE(n, size) bg3_physics_step_code(meta, n, code.rw, size, at)
    for (int k = 0; k < PLACES; k++) memcpy(w + place[k].at, place[k].is, 16);
    static uint8_t before[0x400];
    memcpy(before, w, sizeof before);
    assert(!CODE(2, SIZE)); // nobody asked for it
    setenv("BG3_PHYSICS_STEP", "1", 1), assert(!CODE(2, SIZE)); // as the game does it
    setenv("BG3_PHYSICS_STEP", "2", 1);
    for (int k = 0; k < PLACES; k++) w[place[k].at + 4] ^= 1, assert(!CODE(2, SIZE)), w[place[k].at + 4] ^= 1; // something else is there
    assert(!CODE(1, SIZE) && !CODE(2, 0x40 + 0x350) && !memcmp(before, w, sizeof before)); // not there, or cut off
    assert(CODE(2, SIZE));
    for (int k = 0; k < PLACES; k++) assert(!memcmp(w + place[k].at + 16, before + place[k].at + 16, 16) && (k == 0 || !memcmp(w + place[k].at + 8, before + place[k].at + 8, 8)));
    // Keeps what the two places load, and returns.
    const uint32_t keeps = 0x1e204001 /* fmov s1, s0 */, other = 0x1e204002 /* fmov s2, s0 */, ret = 0xd65f03c0;
    memcpy(w + 0x270, &keeps, 4), memcpy(w + 0x358, &other, 4), memcpy(w + 0x35c, &ret, 4);
    assert(!os_code_seal(&code));
    g_code = at + 0x40 + COUNT_AT;

    for (int most = 1; most <= 3; most++) {
        bg3_physics_most = (uint32_t)most, bg3_physics_jobs = bg3_physics_wanted = bg3_physics_made = 0;
        static const uint32_t made[4][4] = {{0}, {0, 1, 2, 3}, {0, 1, 1, 2}, {0, 1, 1, 1}};
        uint32_t all = 0, wanted = 0;
        for (int fit = 0; fit < 9; fit++) {
            const int game = fit < 3 ? fit : 3;
            const Out o = run(fit);
            assert(o.made == made[most][game] && o.way == o.written && o.length == o.written);
            if (game) assert(fabsf(o.length * (float)o.made - SIXTIETH * (float)game) < 1e-8f && o.length <= SIXTIETH * (float)most + 1e-8f); // the same time passes
            if (o.made == (uint32_t)game) assert(o.length == SIXTIETH); // to the bit
            all += o.made, wanted += (uint32_t)game;
        }
        assert(bg3_physics_jobs == 8 && bg3_physics_made == all && bg3_physics_wanted == wanted);
        assert(run(-1).made == (uint32_t)-1); // the job makes none then
    }
    g_off = 1, bg3_physics_step_frame(), assert(run(2).made == 2);
    g_off = 0, bg3_physics_step_frame(), assert(run(2).made == 1);
    for (int i = 2; i < 600; i++) bg3_physics_step_frame();
    assert(!bg3_physics_jobs && !bg3_physics_made && !bg3_physics_wanted);
    puts("ok");
}
