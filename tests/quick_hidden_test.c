// Whether something is hidden (quick_hidden.c): the same answers as the game's code, written down here once more, one part of a tile after the other;
// and what the game keeps in registers is kept. With REAL_CODE=<file with the translated function> the game's own code is asked, too.
#include "../runtime/src/quick_hidden.c"
#include "../platform/os/os.h"
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <sys/mman.h>

static int g_ab_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "hidden") && g_ab_off; }
enum { ACROSS = 20, DOWN = 90, SIZE = 0x4000, OTHER = 0x2000 };
typedef struct { float z[2][4]; uint32_t second[4]; } Tile;
static _Alignas(64) Tile g_tiles[ACROSS * DOWN + 1];
static _Alignas(16) uint8_t g_me[0x148];
static uint32_t g_random = 1;
static uint32_t rnd(void) { return g_random = g_random * 1664525 + 1013904223, g_random >> 8; }
static float part(void) { return (float)(rnd() % 100001) / 100000; }
static int32_t whole(float x) { return x >= -2147483648.f && x < 2147483648.f ? (int32_t)x : INT32_MIN; }
static int32_t fit(int32_t v, int32_t most) { v = v < most ? v : most; return v > 0 ? v : 0; }
static int expected(const float at[4], float w) { // x0, x1, y0, y1
    int32_t px[4], size[4];
    float by[4], plus[4];
    memcpy(by, g_me + 0xf0, 16), memcpy(plus, g_me + 0x100, 16), memcpy(size, g_me + 0x110, 16);
    for (int i = 0; i < 4; i++) { volatile float a = at[i] * by[i], b = a + plus[i]; px[i] = fit(whole(b), size[i]); }
    const int32_t x0 = px[0] & ~31, x1 = (px[1] + 32) & ~31, y0 = px[2] & ~3, y1 = (px[3] + 4) & ~3, s0 = px[0] & ~7, s1 = (px[1] + 8) & ~7;
    if (x0 == x1 || y0 == y1) return 3;
    const volatile float z = 1.0f / w;
    int32_t y = y0;
    do {
        int32_t x = x0;
        do {
            const Tile *t = &g_tiles[y / 4 * ACROSS + x / 32];
            for (int l = 0; l < 4; l++) {
                const float a = t->second[l] == ~0u ? t->z[1][l] : t->z[0][l], b = t->second[l] == 0 ? t->z[0][l] : t->z[1][l], there = a < b ? a : b;
                if (x + 8 * l >= s0 && x + 8 * l < s1 && y < y1 && there <= z) return 0;
            }
        } while ((x += 32) < x1);
    } while ((y += 4) < y1);
    return 1;
}
static uint64_t g_stack[0x200], g_left[12];
static int ask(uint64_t code, const float at[4], float w) {
    uint64_t *stack = g_stack + 0x180;
    stack[0] = 0x5678;
    const uint64_t all[3] = {(uint64_t)(uintptr_t)g_me, (uint64_t)(uintptr_t)stack, code};
    const float v[5] = {at[0], at[3], at[1], at[2], w};
    register const uint64_t *a __asm__("x0") = all;
    register const float *b __asm__("x1") = v;
    register uint64_t *left __asm__("x2") = g_left;
    __asm__ volatile("stp x29, x30, [sp, #-16]!\n ldp x7, x4, [%0]\n ldr x25, [%0, #16]\n mov x24, %2\n ldp s0, s1, [%1]\n ldp s2, s3, [%1, #8]\n ldr s4, [%1, #16]\n"
        "mov x3, #33\n mov x5, #55\n mov x12, #12\n mov x13, #13\n mov x14, #14\n mov x15, #15\n mov w17, #9\n blr x25\n"
        "stp x3, x4, [x24]\n stp x5, x12, [x24, #16]\n stp x13, x14, [x24, #32]\n stp x15, x16, [x24, #48]\n stp x17, x0, [x24, #64]\n ldp x29, x30, [sp], #16\n"
        : "+r"(a), "+r"(b), "+r"(left) : : "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x19", "x20", "x21", "x22", "x23", "x24", "x25", "x26", "x27", "x28", "x30",
        "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31", "cc", "memory");
    const uint64_t want[] = {33, (uint64_t)(uintptr_t)(stack + 1), 55, 12, 13, 14, 15, 0x5678};
    assert(!memcmp(g_left, want, sizeof want) && !(uint32_t)g_left[8]);
    return (int)(uint32_t)g_left[9];
}
static void numbers(uint64_t at, const void *is, size_t size) { memcpy((void *)(uintptr_t)at, is, size); }
static void game_memory(void) { // what the game's code reads: its constants, which it works out when first asked
    static const struct { uint64_t at; size_t size; } place[] = {{0x141b6c000, 0xc000}, {0x147d60000, 0x4000}};
    for (int i = 0; i < 2; i++) assert(mmap((void *)(uintptr_t)place[i].at, place[i].size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0) == (void *)(uintptr_t)place[i].at);
    const int32_t parts[4] = {0, 8, 16, 24}, wide[4] = {32, 32, 32, 32}, high[4] = {4, 4, 4, 4}, pad[4] = {0, 32, 0, 4}, mask[4] = {-32, -32, -4, -4}, pad2[4] = {0, 8, 0, 4}, mask2[4] = {-8, -8, -4, -4};
    const float one = 1;
    numbers(0x141b6f0c0, parts, 16), numbers(0x141b72190, wide, 16), numbers(0x141b6dfa0, high, 16), numbers(0x141b755dc, &one, 4);
    numbers(0x147d60d90, pad, 16), numbers(0x147d60db0, mask, 16), numbers(0x147d60dd0, pad2, 16), numbers(0x147d60df0, mask2, 16);
    for (uint64_t at = 0x147d60da0; at <= 0x147d60e00; at += 0x20) *(uint8_t *)(uintptr_t)at = 1;
}
int main(void) {
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{0x140001000, 0x100, 0}, {FN, 0x1000, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    static uint8_t real[0x1000];
    const char *file = getenv("REAL_CODE");
    if (file) { FILE *in = fopen(file, "rb"); assert(in && fread(real, 1, sizeof real, in) == sizeof real); fclose(in), game_memory(); }
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    const uint64_t at = (uint64_t)(uintptr_t)code.exec;
    memset(code.rw, 0, SIZE);
    assert(!bg3_quick_hidden_code(meta, 2, code.rw, SIZE, at)); // nobody asked for it
    setenv("BG3_QUICK_HIDDEN", "1", 1);
    assert(!bg3_quick_hidden_code(meta, 2, code.rw, SIZE, at)); // something else is there
    if (file) memcpy(code.rw + 0x1000, real, 0x1000), memcpy(code.rw + OTHER, real, 0x1000);
    else { // a stand-in that answers 7
        const uint32_t is[] = {0xa9bf7bfd, 0xa9bf148e, 0xf81f8c83, 0xd1014084, 0x528000e0 /* mov w0, #7 */, 0x91014084 /* add x4, x4, #0x50 */, 0xf8408483 /* ldr x3, [x4], #8 */, 0xa8c1148e /* ldp x14, x5, [x4], #16 */,
                               0xf8408490 /* ldr x16, [x4], #8 */, 0x52800011 /* mov w17, #0 */, 0xa8c17bfd /* ldp x29, x30, [sp], #16 */, 0xd65f03c0};
        memcpy(code.rw + 0x1000, is, sizeof is), g_sum = sum_of(code.rw + 0x1000, LENGTH);
    }
    assert(!bg3_quick_hidden_code(meta, 1, code.rw, SIZE, at)); // it isn't there
    setenv("BG3_QUICK_HIDDEN", "2", 1);
    assert(bg3_quick_hidden_code(meta, 2, code.rw, SIZE, at) && !os_code_seal(&code));

    const float by[4] = {320, 320, -180, -180}, plus[4] = {320, 320, 180, 180};
    const int32_t size[4] = {639, 639, 359, 359}, tiles[2] = {ACROSS, DOWN};
    const Tile *p = g_tiles;
    memcpy(g_me + 0xf0, by, 16), memcpy(g_me + 0x100, plus, 16), memcpy(g_me + 0x110, size, 16), memcpy(g_me + 0x12c, tiles, 8), memcpy(g_me + 0x140, &p, 8);
    uint64_t answers[4] = {0};
    for (int round = 0; round < 400; round++) {
        const float far = 1 + 20 * part();
        const int odd = round % 4 == 0;
        for (int i = 0; i < ACROSS * DOWN; i++)
            for (int l = 0; l < 4; l++) {
                Tile *t = &g_tiles[i];
                const uint32_t some[] = {0, ~0u, rnd() * 257u, 1, 0x80000000};
                t->z[0][l] = rnd() % 4 ? part() : far, t->z[1][l] = rnd() % 4 ? part() : far, t->second[l] = some[rnd() % 5];
                if (rnd() % 200 && round % 3) t->z[0][l] = t->z[1][l] = 50 + part();
                if (odd && rnd() % 300 == 0) t->z[rnd() % 2][l] = rnd() % 2 ? NAN : -1;
            }
        for (int i = 0; i < 1000; i++) {
            const float x = 2.4f * part() - 1.2f, y = 2.4f * part() - 1.2f, wide = part() * part() * (rnd() % 8 ? .3f : 2), high = part() * part() * (rnd() % 8 ? .3f : 2);
            float at4[4] = {x, x + wide, y + high, y}, w = 1 / (part() * 30 + .01f);
            static const float strange[] = {NAN, INFINITY, -INFINITY, 1e30f, -1e30f, 0, 7e6f};
            if (odd && rnd() % 20 == 0) at4[rnd() % 4] = strange[rnd() % 7];
            if (odd && rnd() % 40 == 0) w = strange[rnd() % 7];
            const int want = expected(at4, w), ours = bg3_hidden(g_me, at4[0], at4[3], at4[1], at4[2], w);
            assert(ours == want && want >= 0 && want < 4), answers[want]++;
            g_way = 1 + rnd() % 2, bg3_hidden_way = (uint32_t)g_way;
            if (file) assert(ask(at + OTHER, at4, w) == want); // the game's
            assert(ask(at + 0x1000, at4, w) == (g_way == 2 && !file ? 7 : want)); // through the hook: ours, or the game's after ours
        }
    }
    assert(answers[SEEN] > 10000 && answers[HIDDEN] > 10000 && answers[OUTSIDE] > 10);
    if (file) assert(!g_did.wrong && g_did.asked > 100000);
    else assert(g_did.wrong == g_did.asked && g_did.asked > 100000);
    // A picture without tiles, and one that is too small for its numbers: the game's own way
    if (!file) {
        const float middle[4] = {-.5f, .5f, .5f, -.5f};
        g_way = 1, bg3_hidden_way = 1;
        const Tile *none = NULL;
        const int32_t less[2] = {ACROSS, 10};
        memcpy(g_me + 0x140, &none, 8), assert(ask(at + 0x1000, middle, 1) == 7);
        memcpy(g_me + 0x140, &p, 8), memcpy(g_me + 0x12c, less, 8), assert(ask(at + 0x1000, middle, 1) == 7);
        memcpy(g_me + 0x12c, tiles, 8), assert(ask(at + 0x1000, middle, 1) == expected(middle, 1));
        g_ab_off = 1, bg3_quick_hidden_frame(), assert(ask(at + 0x1000, middle, 1) == 7);
        g_ab_off = 0, bg3_quick_hidden_frame(), assert(ask(at + 0x1000, middle, 1) != 7);
    }
    printf("ok\n");
}
