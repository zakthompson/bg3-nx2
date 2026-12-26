// The distances from which and up to which things are shown (quick_ranges.c): the same result to the bit as the game's two loops, written down here
// once more, one box after the other; the right things taken from the game's registers and stack, and everything else as it was.
// With REAL_CODE=<file with the translated code of both functions, one after the other, 0x2000 bytes each> the game's own loops run against ours, too.
#include "../platform/os/os.h"
#include "../runtime/src/quick_ranges.c"
#undef NDEBUG
#include <assert.h>
#include <math.h>

static int g_ab_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "ranges") && g_ab_off; }
enum { MANY = 200, SIZE = 0x8000, EACH = 0x2000 };
static _Alignas(16) float g_a[14][MANY + 16];
static _Alignas(16) uint32_t g_is[MANY + 16], g_before[MANY + 16], g_want[MANY + 16];
static _Alignas(16) uint64_t g_stack[0x400], g_in[16], g_out[16];
static _Alignas(16) float g_vin[16][4], g_vout[16][4];
static uint32_t g_random = 1;
static uint32_t rnd(void) { return g_random = g_random * 1664525 + 1013904223, g_random >> 8; }
static float number(float size) { return ((float)(rnd() % 20001) - 10000) / 10000 * size; }
static float max_(float a, float b) { return a > b ? a : b; }
static float away1(float *const lo[3], float *const hi[3], const float *eye, int i) {
    volatile float sq[3], sum;
    for (int k = 0; k < 3; k++) {
        volatile float a = lo[k][i] - eye[k], b = eye[k] - hi[k][i], d = max_(max_(a, b), 0);
        sq[k] = d * d;
    }
    sum = sq[1] + sq[0];
    return sum = sq[2] + sum;
}
static void call(uint64_t code) {
    const uint64_t all[5] = {(uint64_t)(uintptr_t)g_in, (uint64_t)(uintptr_t)g_out, (uint64_t)(uintptr_t)g_vin, (uint64_t)(uintptr_t)g_vout, code};
    register const uint64_t *of __asm__("x0") = all;
    __asm__ volatile("stp x29, x30, [sp, #-16]!\n ldp x19, x20, [%0]\n ldp x21, x24, [%0, #16]\n ldr x25, [%0, #32]\n"
        "ldp q0, q1, [x21]\n ldp q2, q3, [x21, #32]\n ldp q4, q5, [x21, #64]\n ldp q6, q7, [x21, #96]\n ldp q8, q9, [x21, #128]\n ldp q10, q11, [x21, #160]\n ldp q12, q13, [x21, #192]\n ldp q14, q15, [x21, #224]\n"
        "ldp x0, x1, [x19]\n ldp x2, x3, [x19, #16]\n ldp x4, x5, [x19, #32]\n ldp x6, x7, [x19, #48]\n ldp x8, x9, [x19, #64]\n ldp x10, x11, [x19, #80]\n ldp x12, x13, [x19, #96]\n ldp x14, x15, [x19, #112]\n"
        "blr x25\n"
        "stp x0, x1, [x20]\n stp x2, x3, [x20, #16]\n stp x4, x5, [x20, #32]\n stp x6, x7, [x20, #48]\n stp x8, x9, [x20, #64]\n stp x10, x11, [x20, #80]\n stp x12, x13, [x20, #96]\n stp x14, x15, [x20, #112]\n"
        "stp q0, q1, [x24]\n stp q2, q3, [x24, #32]\n stp q4, q5, [x24, #64]\n stp q6, q7, [x24, #96]\n stp q8, q9, [x24, #128]\n stp q10, q11, [x24, #160]\n stp q12, q13, [x24, #192]\n stp q14, q15, [x24, #224]\n"
        "ldp x29, x30, [sp], #16\n" : "+r"(of) : : "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x19", "x20", "x21", "x22", "x23", "x24",
        "x25", "x26", "x27", "x28", "x30", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23",
        "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31", "cc", "memory");
}
// Which register or place on the stack has which array: lo, hi, range of the first loop, then of the second. From 100: on the stack.
static const int where[PLACES][14] = {{5, 6, 15, 14, 13, 3, 12, 8, 9, 10, 11, 140, 1140, 7}, {3, 6, 14, 8, 5, 13, 15, 7, 9, 10, 11, 340, 324, 12}};
static uint32_t some(int k) { // new boxes, and the game's registers and stack for them; how many
    static const float odd[] = {0, -0.0f, INFINITY, -INFINITY, NAN, 1e38f, -1e38f, 1e-40f};
    const uint32_t n = 1 + rnd() % MANY, outs = rnd() % 5;
    const int odds = rnd() % 2;
    for (int i = 0; i < MANY + 16; i++) {
        for (int s = 0; s < 14; s += 7) {
            for (int c = 0; c < 3; c++) { const float at = number(100), size = fabsf(number(9)); g_a[s + c][i] = at - size, g_a[s + 3 + c][i] = at + size; }
            g_a[s + 6][i] = s ? 2000 + number(2000) : fabsf(number(4000));
            if (odds && rnd() % 60 == 0) g_a[s + rnd() % 7][i] = odd[rnd() % (sizeof odd / sizeof *odd)];
        }
        g_is[i] = rnd() % 5 < outs ? ~0u : 0;
        if (rnd() % 3 == 0 && i % 16 == 0) { const uint32_t v = rnd() % 4 ? ~0u : 0; for (int j = i; j < i + 16 && j < MANY + 16; j++) g_is[j] = v; i += 15; }
    }
    for (int i = 0; i < MANY + 16; i++) // those left out above
        for (int s = 0; s < 14; s += 7) for (int c = 0; c < 3; c++) if (g_a[s + 6][i] == 0) g_a[s + 6][i] = 100;
    memcpy(g_before, g_is, sizeof g_is);
    for (int i = 0; i < 16; i++) g_in[i] = 0x1111111111111111u * (unsigned)i;
    for (int i = 0; i < 16; i++) for (int l = 0; l < 4; l++) g_vin[i][l] = (float)(i + 100 * l);
    for (int i = 0; i < 0x400; i++) g_stack[i] = 0xabc000 + (unsigned)i;
    uint64_t *stack = g_stack + 0x100;
    g_in[4] = (uint64_t)(uintptr_t)stack, g_in[0] = (uint64_t)(uintptr_t)g_is, g_in[1] = n, g_in[2] = 0;
    const int at2[PLACES][2] = {{0x40, 0xd0}, {0xf0, 0xe0}};
    for (int i = 0; i < 14; i++) {
        const uint64_t p = (uint64_t)(uintptr_t)g_a[i];
        if (i == 11 || i == 12) stack[at2[k][i - 11] / 8] = p; else g_in[where[k][i]] = p;
    }
    const float scale = (rnd() % 100) / 50.f;
    for (int l = 0; l < 4; l++) {
        g_vin[0][l] = scale, g_vin[k ? 4 : 9][l] = 0;
        for (int c = 0; c < 3; c++) g_vin[1 + c][l] = l ? g_vin[1 + c][0] : number(100);
    }
    for (uint32_t i = 0; i < MANY + 16; i++) {
        g_want[i] = g_is[i];
        if (i >= (n + 3) / 4 * 4) continue;
        float *lo[3] = {g_a[0], g_a[1], g_a[2]}, *hi[3] = {g_a[3], g_a[4], g_a[5]}, *lo2[3] = {g_a[7], g_a[8], g_a[9]}, *hi2[3] = {g_a[10], g_a[11], g_a[12]};
        const float eye[3] = {g_vin[1][0], g_vin[2][0], g_vin[3][0]};
        volatile float from = g_a[6][i] * scale, upto = g_a[13][i] * scale;
        if (from > away1(lo, hi, eye, (int)i) || away1(lo2, hi2, eye, (int)i) >= upto) g_want[i] = ~0u;
    }
    return n;
}
int main(void) {
    static uint8_t meta[HEADER + 3 * sizeof(Fn)];
    Fn f[3] = {{place[0].fn, 0, 0}, {place[1].fn, EACH, 0}, {0x14f000000, 2 * EACH, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    const char *file = getenv("REAL_CODE");
    static uint8_t real[2 * EACH];
    if (file) { FILE *in = fopen(file, "rb"); assert(in && fread(real, 1, sizeof real, in) == sizeof real); fclose(in); }
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    memset(code.rw, 0, SIZE);
    assert(!bg3_quick_ranges_code(meta, 3, code.rw, SIZE, (uint64_t)(uintptr_t)code.exec)); // nobody asked for it
    setenv("BG3_QUICK_RANGES", "1", 1);
    assert(!bg3_quick_ranges_code(meta, 3, code.rw, SIZE, (uint64_t)(uintptr_t)code.exec)); // something else is there
    const uint32_t ret = 0xd65f03c0;
    for (int k = 0; k < PLACES; k++) {
        uint8_t *p = code.rw + EACH * k;
        if (file) {
            memcpy(p, real + EACH * k, EACH), memcpy(p + 2 * EACH, real + EACH * k, EACH); // ours first, then the game's
            memcpy(p + 2 * EACH + place[k].end, &ret, 4);
        } else { // the game's way: leaves a mark and returns
            const uint32_t mark = 0xd28eeee2; // mov x2, #0x7777
            memcpy(p + place[k].begin + 16, &mark, 4), memcpy(p + place[k].begin + 20, &ret, 4);
            place[k].sum = sum_of(p + place[k].begin, place[k].end - place[k].begin);
        }
        memcpy(p + place[k].end, &ret, 4);
    }
    assert(!bg3_quick_ranges_code(meta, 1, code.rw, SIZE, (uint64_t)(uintptr_t)code.exec)); // one is missing
    setenv("BG3_QUICK_RANGES", "2", 1); // compares with the game's way, too
    assert(bg3_quick_ranges_code(meta, 3, code.rw, SIZE, (uint64_t)(uintptr_t)code.exec) && !os_code_seal(&code));
    const uint64_t at = (uint64_t)(uintptr_t)code.exec;
    uint64_t out = 0, all = 0, changed = 0;
    for (int round = 0; round < 40000; round++) {
        const int k = round % PLACES;
        g_way = 1 + round / 2 % 2;
        const uint32_t n = some(k);
        if (file) {
            call(at + EACH * (uint64_t)(2 + k) + place[k].begin);
            for (int i = 0; i < MANY + 16; i++) assert(g_is[i] == g_want[i]); // the reference is right
            uint64_t left[16];
            memcpy(left, g_out, sizeof left), memcpy(g_is, g_before, sizeof g_is);
            call(at + EACH * (uint64_t)k + place[k].begin);
            assert(!memcmp(left, g_out, sizeof left)); // also in the registers
            for (int v = 0; v < 16; v++) if (v < 4 || v == 9 || v > 11 || (k && v == 4)) assert(v == 9 && k ? 1 : !memcmp(g_vin[v], g_vout[v], 16));
        } else {
            call(at + EACH * (uint64_t)k + place[k].begin);
            assert(g_out[2] == (n + 3) / 4 * 4 && !memcmp(g_vin, g_vout, sizeof g_vin));
            const uint64_t *stack = g_stack + 0x100;
            for (int i = 0; i < 16; i++) {
                if (i == 2) continue;
                uint64_t want = g_in[i];
                if (!k) want = i == 6 ? stack[1] : i == 3 ? stack[8] : i == 14 ? stack[0xd0 / 8] : want;
                else want = i == 3 ? stack[0xf0 / 8] : i == 15 ? stack[0xe0 / 8] : i == 6 ? stack[10] : i == 8 ? stack[8] : i == 14 ? (uint32_t)stack[0xb0 / 8] : want;
                assert(g_out[i] == want);
            }
        }
        for (int i = 0; i < MANY + 16; i++) assert(g_is[i] == g_want[i]), all += (uint32_t)i < n, out += (uint32_t)i < n && g_is[i], changed += g_is[i] != g_before[i];
    }
    assert(!g_did.wrong && g_did.spared > 1000 && g_did.groups > g_did.spared + 1000 && changed > 1000 && out < all);
    g_ab_off = 1, bg3_quick_ranges_frame();
    if (!file) for (int k = 0; k < PLACES; k++) { some(k), call(at + EACH * (uint64_t)k + place[k].begin); assert(g_out[2] == 0x7777 && !memcmp(g_is, g_before, sizeof g_is)); } // the game's way
    for (int i = 1; i < 300; i++) bg3_quick_ranges_frame();
    printf("ok\n");
}
