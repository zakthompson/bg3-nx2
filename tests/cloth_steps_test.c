// The clothes' simulation with fewer steps: a stand-in with the same instructions at the place.
#include "../platform/os/os.h"
#include "../runtime/src/cloth_steps.c"
#include <assert.h>

static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "steps") && g_off; }
static uint64_t g_code;
static uint32_t run(int wanted) { // returns the steps written; the number as a float must be the same
    uint32_t state[4] = {0x55555555, 0x55555555, 0x55555555, 0x55555555};
    register uint64_t x9 __asm__("x9") = g_code, x7 __asm__("x7") = (uint64_t)(uintptr_t)state, x0 __asm__("x0") = (uint32_t)wanted, x13 __asm__("x13") = 1;
    register uint64_t x4 __asm__("x4") = 4, x6 __asm__("x6") = 6;
    register float s0 __asm__("s0") = 0.5f, s1 __asm__("s1") = 1.0f, s3 __asm__("s3") = 0;
    __asm__ volatile("blr x9" : "+r"(x9), "+r"(x7), "+r"(x0), "+r"(x13), "+r"(x4), "+r"(x6), "+w"(s0), "+w"(s1), "+w"(s3)::"x16", "x17", "x22", "x23", "x30", "cc", "memory");
    assert(x7 == (uint64_t)(uintptr_t)state && (int)x0 == wanted && x4 == 4 && x6 == 6 && s0 == 0.5f && s1 == 1.0f);
    assert(state[0] == x13 && s3 == (float)state[0] && state[1] == 0x55555555 && state[3] == 0x55555555);
    return state[0];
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
    const uint32_t nop = 0xd503201f, ret = 0xd65f03c0;
    for (int i = 0; i < 0x100 / 4; i++) memcpy(w + i * 4, &nop, 4);
    memcpy(w + AT, is, 16), memcpy(w + AT + 20, &ret, 4);
    static uint8_t before[0x100];
    memcpy(before, w, sizeof before);
#define CODE(n, size) bg3_cloth_steps_code(meta, n, code.rw, size, at)
    assert(!CODE(2, SIZE)); // nobody asked for it
    setenv("BG3_CLOTH_STEPS", "0", 1), assert(!CODE(2, SIZE));
    setenv("BG3_CLOTH_STEPS", "4", 1);
    w[AT + 4] ^= 1, assert(!CODE(2, SIZE)), w[AT + 4] ^= 1; // something else is there
    assert(!CODE(1, SIZE) && !CODE(2, 0x40 + AT + 12) && !memcmp(before, w, sizeof before)); // not there, or cut off
    assert(CODE(2, SIZE) && !memcmp(before, w, AT) && !memcmp(before + AT + 16, w + AT + 16, sizeof before - AT - 16));
    assert(!os_code_seal(&code));
    g_code = at + 0x40 + AT;

    uint32_t made = 0;
    for (int k = -3; k < 50; k++) {
        const uint32_t game = k < 1 ? 1 : (uint32_t)k, got = run(k);
        assert(got == (game < 4 ? game : 4));
        made += got;
    }
    assert(bg3_cloth_steps_made == made && bg3_cloth_steps_wanted[0] == 0 && bg3_cloth_steps_wanted[1] == 5 && bg3_cloth_steps_wanted[4] == 1 && bg3_cloth_steps_wanted[31] == 19);
    g_off = 1, bg3_cloth_steps_frame(), assert(run(12) == 12 && run(0) == 1);
    g_off = 0, bg3_cloth_steps_frame(), assert(run(12) == 4);
    for (int i = 2; i < 600; i++) bg3_cloth_steps_frame();
    assert(!bg3_cloth_steps_made && !bg3_cloth_steps_wanted[1] && !bg3_cloth_steps_wanted[31]);
    puts("ok");
}
