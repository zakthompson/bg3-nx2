// What to load, without working out what is settled (quick_spheres.c): that the result is the same to the bit as that of the game's way,
// written down here once more, one thing after the other; that the checks take the right things from the game's registers and stack and
// leave alone what a function has to; and that nothing is changed if the code isn't the expected one.
#include "../platform/os/os.h"
#include "../runtime/src/quick_spheres.c"
#undef NDEBUG
#include <assert.h>
#include <math.h>

uint64_t g_bg3_moved;
static int g_ab_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "spheres") && g_ab_off; }

enum { MANY = 200 };
static _Alignas(16) float g_at[3][MANY + 16], g_radius[MANY + 16], g_reach[MANY + 16], g_planes[16 * 10], g_eye[16], g_size[2];
static _Alignas(16) float g_numbers[0x100 / 4]; // where the game keeps its own
static _Alignas(16) uint32_t g_out[MANY + 16], g_before[MANY + 16];
static uint32_t g_random = 1;
static uint32_t rnd(void) { return g_random = g_random * 1664525 + 1013904223, g_random >> 8; }
static float number(float size) { return ((float)(rnd() % 20001) - 10000) / 10000 * size; }
static float odd(void) {
    static const float is[] = {0, -0.0f, INFINITY, -INFINITY, NAN, 1e38f, -1e38f, 1e-40f};
    return is[rnd() % (sizeof is / sizeof *is)];
}
static float either(int odds, float usual) { return odds && rnd() % 30 == 0 ? odd() : usual; }

static uint32_t expected(int n_planes, float more, uint32_t i) { // whether it is out
    const uint32_t l = i % 4;
    int out = 0;
    const float x = g_at[0][i], y = g_at[1][i], z = g_at[2][i], r = g_radius[i];
    for (int p = 0; p < n_planes; p++) {
        const float *n = g_planes + 16 * p + l;
        const volatile float a = x * n[0], b = y * n[4], c = z * n[8], cd = c + n[12], ba = b + a, sum = cd + ba, behind = 0 - r;
        out |= sum <= behind;
    }
    const volatile float dx = x - g_eye[l], dy = y - g_eye[4 + l], dz = z - g_eye[8 + l], xx = dx * dx, yy = dy * dy, zz = dz * dz, yx = yy + xx, squared = zz + yx;
    const volatile float reach = g_reach[i] + more, least = reach < g_eye[12 + l] ? reach : g_eye[12 + l], far = least + r, far2 = far * far;
    out |= far2 <= squared;
    const volatile float away = sqrtf(squared), inverse = 1.0f / g_size[1], t0 = inverse * away, t1 = t0 < g_numbers[l] ? t0 : g_numbers[l], t = t1 * t1, d0 = away - r;
    const volatile float d = d0 > g_numbers[0x60 / 4 + l] ? d0 : g_numbers[0x60 / 4 + l], u2 = t * t, u4 = u2 * u2, u5 = u4 * t, u = u5 * g_size[0], q = r / d;
    return (out | (q <= u)) ? ~0u : 0;
}

// Calls a hook as the game does: its registers, its own stack, and the address to come back to on that.
typedef struct { uint64_t x[18]; float v0[4]; } Call;
void enter(const void *fn, Call *c);
__asm__(".text\n.p2align 4\n.globl " SYM("enter") "\n" SYM("enter") ":\n"
        "stp x29, x30, [sp, #-112]!\n stp x19, x20, [sp, #16]\n stp x21, x22, [sp, #32]\n stp x23, x24, [sp, #48]\n stp x25, x26, [sp, #64]\n stp x27, x28, [sp, #80]\n str d8, [sp, #96]\n"
        "mov x19, x1\n mov x20, x0\n ldr q0, [x19, #144]\n ldp x0, x1, [x19]\n ldp x2, x3, [x19, #16]\n ldp x4, x5, [x19, #32]\n ldp x6, x7, [x19, #48]\n"
        "ldp x8, x9, [x19, #64]\n ldp x10, x11, [x19, #80]\n ldp x12, x13, [x19, #96]\n ldp x14, x15, [x19, #112]\n blr x20\n"
        "stp x2, x3, [x19, #16]\n stp x4, x5, [x19, #32]\n stp x12, x13, [x19, #96]\n stp x14, x15, [x19, #112]\n stp x16, x17, [x19, #128]\n"
        "ldp x19, x20, [sp, #16]\n ldp x21, x22, [sp, #32]\n ldp x23, x24, [sp, #48]\n ldp x25, x26, [sp, #64]\n ldp x27, x28, [sp, #80]\n ldr d8, [sp, #96]\n ldp x29, x30, [sp], #112\n ret\n"
        // Stands for the rest of the game's function: notes how many things it was called for, and returns as it does.
        ".globl " SYM("stand_in") "\n" SYM("stand_in") ":\n mov x0, x6\n stp x29, x30, [sp, #-16]!\n sub sp, sp, #64\n stp x2, x3, [sp]\n stp x4, x5, [sp, #16]\n stp x12, x13, [sp, #32]\n stp x14, x15, [sp, #48]\n"
        "bl " SYM("noted") "\n ldp x2, x3, [sp]\n ldp x4, x5, [sp, #16]\n ldp x12, x13, [sp, #32]\n ldp x14, x15, [sp, #48]\n add sp, sp, #64\n ldp x29, x30, [sp], #16\n ldr x16, [x4], #8\n mov w17, #0\n ret\n");
extern char stand_in[];
static uint64_t g_noted;
static int g_does, g_n_planes;
static float g_more;
__attribute__((used)) void noted(uint64_t n) {
    g_noted = n;
    if (g_does) for (uint32_t i = 0; i < (n + 3) / 4 * 4; i++) g_out[i] = g_now.second ? g_out[i] & expected(g_n_planes, g_more, i) : g_out[i] | expected(g_n_planes, g_more, i);
}
static void call(int second, uint32_t n, int n_planes, float more) {
    static uint64_t stack[64];
    const uint64_t list[2] = {(uint64_t)(uintptr_t)g_planes, (uint64_t)(uintptr_t)(g_planes + 16 * n_planes)}, *lists = list;
    const float *eye = g_eye;
    uint32_t *out = g_out;
    Call c;
    for (uint64_t i = 0; i < 18; i++) c.x[i] = 0xabc00 + i;
    uint64_t *top = stack + 32;
    c.x[7] = (uint64_t)(uintptr_t)g_at[0], c.x[6] = c.x[7] + 4 * n, c.x[2] = (uint64_t)(uintptr_t)g_at[1], c.x[8] = (uint64_t)(uintptr_t)g_at[2], c.x[4] = (uint64_t)(uintptr_t)top;
    c.v0[0] = more, c.v0[1] = c.v0[2] = c.v0[3] = 99;
    top[0] = 0x140001234, top[1] = (uint64_t)(uintptr_t)g_radius, top[2] = 1, top[3] = (uint64_t)(uintptr_t)g_reach, top[4] = 1;
    top[5] = (uint64_t)(uintptr_t)g_size, top[6] = (uint64_t)(uintptr_t)&out, top[7] = (uint64_t)(uintptr_t)&eye, top[8] = (uint64_t)(uintptr_t)&lists;
    g_n_planes = n_planes, g_more = more;
    enter(second ? bg3_spheres_second_hook : bg3_spheres_first_hook, &c);
    assert(c.x[4] == (uint64_t)(uintptr_t)(top + 1) && c.x[16] == 0x140001234 && (uint32_t)c.x[17] == 0);
    assert(c.x[3] == 0xabc03 && c.x[5] == 0xabc05);
    for (uint64_t i = 12; i < 16; i++) assert(c.x[i] == 0xabc00 + i);
}
static void fill(int odds) {
    for (int i = 0; i < MANY + 16; i++) {
        for (int k = 0; k < 3; k++) g_at[k][i] = either(odds, number(150));
        g_radius[i] = either(odds, fabsf(number(8))), g_reach[i] = either(odds, fabsf(number(200)));
    }
    for (int k = 0; k < 4; k++) for (int l = 0; l < 4; l++) g_eye[4 * k + l] = either(odds, l ? g_eye[4 * k] : k == 3 ? 60 + fabsf(number(200)) : number(100));
    for (int p = 0; p < 10; p++) for (int k = 0; k < 4; k++) for (int l = 0; l < 4; l++) g_planes[16 * p + 4 * k + l] = either(odds, l ? g_planes[16 * p + 4 * k] : k == 3 ? 60 + number(80) : number(1));
    g_size[0] = either(odds, fabsf(number(0.5f))), g_size[1] = either(odds, 1 + fabsf(number(300)));
    const uint32_t kind = rnd() % 3;
    uint32_t all = rnd() & 1 ? ~0u : 0;
    for (int i = 0; i < MANY + 16; i++) {
        if (kind == 1 && rnd() % 12 == 0) all = ~all;
        g_before[i] = kind == 2 ? rnd() * 5u : all;
    }
}
static void same(void) {
    uint32_t sized = 0, settled = 0;
    for (int round = 0; round < 20000; round++) {
        fill(round % 3 == 0);
        const int second = rnd() & 1, planes = (int)(rnd() % 10);
        const uint32_t n = rnd() % MANY;
        const float more = rnd() & 1 ? number(20) : 0;
        memcpy(g_out, g_before, sizeof g_out), g_noted = 0;
        call(second, n, planes, more);
        assert(!g_noted);
        for (uint32_t i = 0; i < MANY + 16; i++) {
            const uint32_t out = i < (n + 3) / 4 * 4 ? expected(planes, more, i) : 0, is = i < (n + 3) / 4 * 4 ? second ? g_before[i] & out : g_before[i] | out : g_before[i];
            assert(g_out[i] == is);
        }
        sized += (uint32_t)__atomic_exchange_n(&g_did.of[second].sized, 0, __ATOMIC_RELAXED), settled += (uint32_t)__atomic_exchange_n(&g_did.of[second].settled, 0, __ATOMIC_RELAXED);
    }
    assert(sized > 1000 && settled > 1000); // both ways were met
}
static void turns(void) { // in its turns the game does it, and with 2 both do
    fill(0), memcpy(g_out, g_before, sizeof g_out);
    g_off = 1, call(0, 37, 3, 0), g_off = 0;
    assert(g_noted == 37 && !memcmp(g_out, g_before, sizeof g_out));
    g_way = 2, g_does = 1;
    for (int second = 0; second < 2; second++) for (int k = 0; k < 200; k++) fill(k & 1), memcpy(g_out, g_before, sizeof g_out), call(second, 90, 4, 3);
    assert(!g_did.wrong);
    g_does = 0, fill(0); // a stand-in that leaves out everything: that has to be seen
    for (int i = 0; i < MANY + 16; i++) g_out[i] = 0, g_reach[i] = 0;
    call(0, 90, 0, -1000), assert(g_did.wrong);
    g_way = 1, g_did.wrong = 0;
}
static void code(void) {
    enum { SIZE = 0x1000, A = 0x200, B = 0x600 };
    static uint8_t image[SIZE], was[SIZE], meta[HEADER + 3 * sizeof(Fn)];
    const Fn f[3] = {{SECOND, B, 0}, {0x140000000, 0, 0}, {FIRST, A, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    for (int k = 0; k < 2; k++) {
        uint8_t *at = image + (k ? B : A);
        memcpy(at, starts, sizeof starts), memcpy(at + CHANGES, &changes[k], 4), memcpy(at + LEAVES, leaves, sizeof leaves);
    }
    memcpy(was, image, SIZE), g_way = 0;
    unsetenv("BG3_QUICK_SPHERES"), assert(!bg3_quick_spheres_code(meta, 3, image, SIZE, 0) && !memcmp(was, image, SIZE));
    setenv("BG3_QUICK_SPHERES", "1", 1);
    static const int spoiled[] = {A, A + 60, A + CHANGES, B + CHANGES, B + LEAVES, B + LEAVES + 8};
    for (unsigned i = 0; i < sizeof spoiled / sizeof *spoiled; i++) {
        image[spoiled[i]] ^= 1;
        assert(!bg3_quick_spheres_code(meta, 3, image, SIZE, 0) && !g_way);
        image[spoiled[i]] ^= 1, assert(!memcmp(was, image, SIZE));
    }
    assert(!bg3_quick_spheres_code(meta, 2, image, SIZE, 0) && !memcmp(was, image, SIZE)); // one of them isn't there
    assert(bg3_quick_spheres_code(meta, 3, image, SIZE, 0x5000) == 1 && g_way == 1);
    assert(bg3_spheres_first_on == 0x5000 + A + 16 && bg3_spheres_second_on == 0x5000 + B + 16);
    uint64_t to;
    memcpy(&to, image + B + 8, 8), assert(to == (uint64_t)(uintptr_t)bg3_spheres_second_hook);
    assert(!memcmp(was + A + 16, image + A + 16, B - A - 16));
}
int main(void) {
    for (int l = 0; l < 4; l++) g_numbers[l] = 1, g_numbers[0x60 / 4 + l] = 0.001f;
    g_bg3_moved = (uint64_t)(uintptr_t)g_numbers - NEAR;
    code();
    bg3_spheres_first_on = bg3_spheres_second_on = (uint64_t)(uintptr_t)stand_in;
    same(), turns();
    g_ab_off = 1, bg3_quick_spheres_frame(), assert(g_off == 1), g_ab_off = 0, bg3_quick_spheres_frame(), assert(!g_off);
    puts("quick_spheres_test: ok");
}
