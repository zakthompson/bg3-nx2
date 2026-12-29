// Testing boxes sixteen at a time (quick_boxes.c): that the result is the same to the bit as that of the game's way, written down
// here once more, one box after the other; and that the checks take the right things from the game's registers and stack, leave
// everything else as it was, and go on at the right place. With stand-ins for the game's functions with the same instructions.
#include "../platform/os/os.h"
#include "../runtime/src/quick_boxes.c"
#undef NDEBUG
#include <assert.h>
#include <math.h>

uint64_t g_bg3_moved;
static int g_ab_off;
static int g_ab_planes;
int bg3_ab_off(const char *name) { return (!strcmp(name, "boxes") && g_ab_off) || (!strcmp(name, "planes") && g_ab_planes); }

// ---- What x86 does
static float max_(float a, float b) { return a > b ? a : b; }
static float min_(float a, float b) { return a < b ? a : b; }
static _Alignas(16) float g_numbers[0x100 / 4]; // where the game keeps its own
static uint32_t expected(const Boxes *b, uint32_t i) {
    int out = 0;
    for (int64_t p = 0; p < b->n_planes; p++) {
        const float *n = b->planes + 16 * p + i % 4;
        volatile float x = max_(b->lo[0][i] * n[0], b->hi[0][i] * n[0]), y = max_(b->lo[1][i] * n[4], b->hi[1][i] * n[4]), z = max_(b->lo[2][i] * n[8], b->hi[2][i] * n[8]);
        volatile float zd = z + n[12], yx = y + x;
        out |= zd + yx <= 0;
    }
    if (out || !b->sized || b->any_size[i]) return out ? ~0u : 0;
    volatile float sum = 0, far, t, u, d;
    float sq[3];
    for (int k = 0; k < 3; k++) {
        volatile float s = b->lo[k][i] + b->hi[k][i], m = s * g_numbers[0x40 / 4], e = b->eye[k] - m;
        sq[k] = e * e;
    }
    sum = sq[1] + sq[0], sum = sq[2] + sum, far = sqrtf(sum);
    volatile float one = 1.0f / b->reach, a = one * far;
    t = min_(a, g_numbers[0]), d = far - b->radius[i], d = max_(d, g_numbers[0x60 / 4]), t = t * t;
    u = t * t, u = u * u, u = u * t, u = u * b->scale;
    return b->radius[i] / d <= u ? ~0u : 0;
}

enum { MANY = 200, AT_BOXES = 0x40, AT_LISTS = 0x4000, SIZE = 0x8000 };
static _Alignas(16) float g_lo[3][MANY + 16], g_hi[3][MANY + 16], g_radius[MANY + 16], g_planes[16 * 70];
static int8_t g_any[MANY + 16];
static _Alignas(16) uint32_t g_got[MANY + 16];
static uint32_t g_random = 1;
static uint32_t rnd(void) { return g_random = g_random * 1664525 + 1013904223, g_random >> 8; }
static float number(float size) { return ((float)(rnd() % 20001) - 10000) / 10000 * size; }
static float odd(void) { // rarely met
    static const float is[] = {0, -0.0f, INFINITY, -INFINITY, NAN, FP_NAN, 1e38f, -1e38f, 1e-40f};
    return is[rnd() % (sizeof is / sizeof *is)];
}
static Boxes some(int odds) {
    Boxes b = {.planes = g_planes, .n_planes = rnd() % 8, .out = g_got, .n = rnd() % MANY, .sized = rnd() % 2, .any_size = g_any, .radius = g_radius,
               .eye = {number(100), number(100), number(100)}, .scale = (rnd() % 100) / 1000.f, .reach = 1 + rnd() % 100};
    if (rnd() % 50 == 0) b.n_planes = 15 + rnd() % 4;
    if (rnd() % 50 == 0) b.n_planes = 17 + rnd() % 50;
    for (int64_t p = 0; p < b.n_planes; p++) {
        for (int k = 0; k < 4; k++) {
            const float is = odds && rnd() % 40 == 0 ? odd() : k == 3 ? 40 + number(60) : rnd() % 8 ? number(1) : 0;
            for (int l = 0; l < 4; l++) g_planes[16 * p + 4 * k + l] = is;
        }
        if (odds && rnd() % 100 == 0) g_planes[16 * p + rnd() % 16] = number(3); // not the same four times
    }
    const int neighbours = rnd() % 2; // as in the game, where most planes leave out none of sixteen
    float around[3] = {0};
    for (int i = 0; i < MANY + 16; i++) {
        for (int k = 0; k < 3; k++) {
            if (i % 16 == 0) around[k] = number(60);
            const float at = neighbours ? around[k] + number(6) : number(100), size = rnd() % 9 ? fabsf(number(5)) : 0;
            g_lo[k][i] = at - size, g_hi[k][i] = at + size;
            if (odds && rnd() % 200 == 0) g_lo[k][i] = odd();
            if (odds && rnd() % 200 == 0) g_hi[k][i] = odd();
            if (odds && rnd() % 200 == 0) g_lo[k][i] = 3e38f, g_hi[k][i] = -3e38f; // an empty one
        }
        g_radius[i] = fabsf(number(5)), g_any[i] = rnd() % 4 == 0;
        g_got[i] = 0x12345678;
    }
    if (odds && rnd() % 2) { // many places where nothing is, all alike
        const float lo = rnd() % 3 ? 3e38f : odd(), hi = rnd() % 3 ? -3e38f : odd();
        const uint32_t share = 1 + rnd() % 8;
        for (int i = 0; i < MANY + 16; i++)
            if (rnd() % 8 < share) for (int k = 0; k < 3; k++) g_lo[k][i] = lo, g_hi[k][i] = hi;
    }
    for (int k = 0; k < 3; k++) b.lo[k] = g_lo[k], b.hi[k] = g_hi[k];
    return b;
}
static void right(const Boxes *b) {
    for (uint32_t i = 0; i < b->n; i++) {
        if (g_got[i] != expected(b, i)) printf("box %u of %u, %d planes, sized %u: %x\n", i, b->n, (int)b->n_planes, b->sized, g_got[i]);
        assert(g_got[i] == expected(b, i));
    }
    for (uint32_t i = (b->n + 3) / 4 * 4; i < MANY + 16; i++) assert(g_got[i] == 0x12345678);
}

// ---- The checks
static OsCode g_place;
static uint64_t g_code, g_in[16], g_out[16], g_stack[0x800], g_returned[2]; // the address it went back to, and whether all went well
static double g_vin[32][2], g_vout[32][2];

static void call(void) { // g_code with g_in and g_vin; w17 is what the game's functions return in it
    const uint64_t all[6] = {(uint64_t)(uintptr_t)g_in, (uint64_t)(uintptr_t)g_out, (uint64_t)(uintptr_t)g_vin, (uint64_t)(uintptr_t)g_vout, g_code, (uint64_t)(uintptr_t)g_returned};
    register const uint64_t *of __asm__("x0") = all;
    __asm__ volatile(
        "stp x29, x30, [sp, #-16]!\n"
        "ldp x19, x20, [%0]\n ldp x21, x24, [%0, #16]\n ldp x25, x26, [%0, #32]\n"
        "ld1 {v0.2d, v1.2d, v2.2d, v3.2d}, [x21], #64\n ld1 {v4.2d, v5.2d, v6.2d, v7.2d}, [x21], #64\n"
        "ld1 {v8.2d, v9.2d, v10.2d, v11.2d}, [x21], #64\n ld1 {v12.2d, v13.2d, v14.2d, v15.2d}, [x21], #64\n"
        "ld1 {v16.2d, v17.2d, v18.2d, v19.2d}, [x21], #64\n ld1 {v20.2d, v21.2d, v22.2d, v23.2d}, [x21], #64\n"
        "ld1 {v24.2d, v25.2d, v26.2d, v27.2d}, [x21], #64\n ld1 {v28.2d, v29.2d, v30.2d, v31.2d}, [x21], #64\n"
        "ldp x0, x1, [x19]\n ldp x2, x3, [x19, #16]\n ldp x4, x5, [x19, #32]\n ldp x6, x7, [x19, #48]\n"
        "ldp x8, x9, [x19, #64]\n ldp x10, x11, [x19, #80]\n ldp x12, x13, [x19, #96]\n ldp x14, x15, [x19, #112]\n"
        "blr x25\n"
        "stp x16, x17, [x26]\n"
        "stp x0, x1, [x20]\n stp x2, x3, [x20, #16]\n stp x4, x5, [x20, #32]\n stp x6, x7, [x20, #48]\n"
        "stp x8, x9, [x20, #64]\n stp x10, x11, [x20, #80]\n stp x12, x13, [x20, #96]\n stp x14, x15, [x20, #112]\n"
        "st1 {v0.2d, v1.2d, v2.2d, v3.2d}, [x24], #64\n st1 {v4.2d, v5.2d, v6.2d, v7.2d}, [x24], #64\n"
        "st1 {v8.2d, v9.2d, v10.2d, v11.2d}, [x24], #64\n st1 {v12.2d, v13.2d, v14.2d, v15.2d}, [x24], #64\n"
        "st1 {v16.2d, v17.2d, v18.2d, v19.2d}, [x24], #64\n st1 {v20.2d, v21.2d, v22.2d, v23.2d}, [x24], #64\n"
        "st1 {v24.2d, v25.2d, v26.2d, v27.2d}, [x24], #64\n st1 {v28.2d, v29.2d, v30.2d, v31.2d}, [x24], #64\n"
        "ldp x29, x30, [sp], #16\n"
        : "+r"(of)
        : : "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x19", "x20", "x21",
          "x22", "x23", "x24", "x25", "x26", "x27", "x28", "x30", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12",
          "v13", "v14", "v15", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31", "cc", "memory");
}
static void clear(uint32_t at, uint64_t *stack) {
    for (int i = 0; i < 16; i++) g_in[i] = 0x1111111111111111u * (unsigned)i;
    for (int i = 0; i < 32; i++) g_vin[i][0] = i + 0.5, g_vin[i][1] = -i;
    g_in[4] = (uint64_t)(uintptr_t)stack, g_code = g_place.exec + at;
}
static void whole(const Boxes *b) {
    uint64_t *stack = g_stack + 0x200, of[14] = {0};
    for (int k = 0; k < 3; k++) of[2 * k] = (uint64_t)(uintptr_t)b->lo[k], of[6 + 2 * k] = (uint64_t)(uintptr_t)b->hi[k];
    of[1] = of[0] + b->n * 4, of[12] = (uint64_t)(uintptr_t)b->any_size;
    clear(AT_BOXES, stack);
    g_in[7] = (uint64_t)(uintptr_t)of, g_in[6] = (uint64_t)(uintptr_t)g_got, g_in[2] = (uint64_t)(uintptr_t)g_planes, g_in[1] = g_in[2] + (uint64_t)b->n_planes * 64;
    stack[0] = 0x5678, stack[7] = 0xffffffffffffff00 | b->sized;
    memcpy((char *)stack + 8, b->eye, 12), memcpy(stack + 3, &b->radius, 8), memcpy(stack + 5, &b->scale, 4), memcpy((char *)stack + 0x2c, &b->reach, 4);
    call();
    assert(g_returned[0] == 0x5678 && !(uint32_t)g_returned[1] && g_out[4] == g_in[4] + 8);
    if (g_ab_off || g_way == 2) assert(g_out[1] == (uint64_t)b->n_planes && g_out[0] == of[0] && g_out[3] == g_in[3] && g_out[12] == g_in[12]);
    else for (int i = 0; i < 16; i++) assert(i == 4 || g_out[i] == g_in[i]);
    assert(!memcmp(g_vin, g_vout, sizeof g_vin));
}
static void within(const Boxes *b) { // the function's frame is at `stack`; behind the loop it returns what it finds
    static _Alignas(16) uint8_t view[0x200], cell[0x400];
    uint64_t *stack = g_stack + 0x200;
    memcpy(view + 0x28, b->eye, 12), memcpy(cell + 0x2e0, &b->any_size, 8), memcpy(cell + 0x1f0, &b->radius, 8);
    clear(AT_LISTS + BEFORE_LOOP, stack);
    const uint64_t in[] = {(uint64_t)(uintptr_t)b->out, (uint64_t)(uintptr_t)b->lo[0], 0x22, 0x33};
    memcpy(g_in, in, sizeof in);
    g_in[13] = (uint64_t)(uintptr_t)b->lo[1], g_in[6] = (uint64_t)(uintptr_t)b->lo[2], g_in[7] = (uint64_t)(uintptr_t)b->hi[0], g_in[8] = (uint64_t)(uintptr_t)b->hi[1], g_in[9] = (uint64_t)(uintptr_t)b->hi[2];
    g_in[10] = (uint64_t)b->n_planes, g_in[11] = g_in[1] + b->n * 4ull;
    float v2[4] = {b->scale, b->reach, 7, 8};
    memcpy(g_vin[2], v2, 16);
    memset(stack, 0, 0x400), stack[1] = (uint64_t)(uintptr_t)view, stack[3] = (uint64_t)(uintptr_t)cell, stack[8] = 0xabcd, stack[18] = 0xef01, stack[0x400 / 8 + 96] = 0;
    memcpy((char *)stack + 0x3b0, g_planes, (size_t)b->n_planes * 64);
    call();
    assert(g_out[14] == 0xef01 && g_out[4] == g_in[4]);
    for (int i = 0; i < 10; i++) assert(i == 4 || i == 2 || i == 3 || g_out[i] == g_in[i]);
    assert(g_out[5] == g_in[5] && g_out[10] == g_in[10] && g_out[13] == g_in[13]);
    if (!b->n || (g_way == 1 && !g_ab_off)) assert(g_out[12] == (b->n ? 0xabcd : (g_in[12] & 0xffffffff00000000)));
    else assert(g_out[12] == 0x7777); // the game's loop ran
    for (int i = 4; i < 32; i++) assert(!memcmp(g_vin[i], g_vout[i], 16));
}

int main(void) {
    enum { FN = 2 };
    // Stand-ins: the game's function up to its loop, which only puts back what it took from the stack; and the piece of the other from before its loop.
    assert(!os_code_alloc(&g_place, SIZE));
    uint32_t *code = calloc(1, SIZE);
    const uint32_t nop = 0xd503201f, ret = 0xd65f03c0;
    for (int i = 0; i < SIZE / 4; i++) code[i] = nop;
    memcpy(code + AT_BOXES / 4, boxes_start, sizeof boxes_start), memcpy(code + (AT_BOXES + BOXES_END) / 4, boxes_end, sizeof boxes_end);
    code[(AT_BOXES + 0x34) / 4] = 0x54000001 | (BOXES_END - 0x34) / 4 << 5; // b.ne: to the end, as the numbers that are checked say otherwise
    uint32_t *lists = code + AT_LISTS / 4;
    memcpy(lists + BEFORE_LOOP / 4, before_loop, sizeof before_loop), memcpy(lists + STORES / 4, stores, sizeof stores), memcpy(lists + IN_LISTS_END / 4, lists_end, sizeof lists_end);
    struct { uint8_t header[HEADER]; Fn f[FN]; } meta = {.f = {{BOXES, AT_BOXES, 0}, {LISTS, AT_LISTS, 0}}};
    g_bg3_moved = (uint64_t)(uintptr_t)g_numbers - NEAR;
    const float near[4] = {1, 1, 1, 1}, half = 0.5f, least = 0.001f;
    memcpy(g_numbers, near, 16);
    for (int i = 0; i < 4; i++) g_numbers[0x40 / 4 + i] = half, g_numbers[0x60 / 4 + i] = least;

    // Not asked for, or something else there: nothing changes.
    uint32_t *copy = malloc(SIZE);
    memcpy(copy, code, SIZE);
    const uint64_t at = g_place.exec;
    code[(AT_BOXES + 0x34) / 4] = boxes_start[13];
    assert(!bg3_quick_boxes_code((uint8_t *)&meta, FN, (uint8_t *)code, SIZE, at));
    setenv("BG3_QUICK_BOXES", "1", 1);
    const uint32_t places[] = {AT_BOXES + 8, AT_BOXES + BOXES_END + 4, AT_LISTS + BEFORE_LOOP + 60, AT_LISTS + STORES + 4, AT_LISTS + IN_LISTS_END};
    for (unsigned i = 0; i < sizeof places / 4; i++) {
        const uint32_t was = code[places[i] / 4];
        code[places[i] / 4] = nop;
        memcpy(copy, code, SIZE);
        assert(!bg3_quick_boxes_code((uint8_t *)&meta, FN, (uint8_t *)code, SIZE, at) && !memcmp(copy, code, SIZE));
        code[places[i] / 4] = was;
    }
    assert(!bg3_quick_boxes_code((uint8_t *)&meta, 1, (uint8_t *)code, SIZE, at));
    assert(bg3_quick_boxes_code((uint8_t *)&meta, FN, (uint8_t *)code, SIZE, at));
    // Now what the stand-ins do instead of the game's loops: the first goes to its end, the second marks that it ran.
    code[(AT_BOXES + 0x34) / 4] = 0x14000000 | (BOXES_END - 0x34) / 4;
    lists[(BEFORE_LOOP + 0x2c) / 4] = 0x5400000d | (0x1000 - BEFORE_LOOP - 0x2c) / 4 << 5; // b.le: nothing to test
    lists[0x738 / 4] = 0xd28eeeec /* mov x12, #0x7777 */, lists[0x73c / 4] = 0x14000000 | (IN_LISTS_END - 0x73c) / 4;
    lists[0x1000 / 4] = lists_end[0], lists[0x1004 / 4] = ret, lists[IN_LISTS_END / 4 + 1] = ret;
    memcpy(g_place.rw, code, SIZE), assert(!os_code_seal(&g_place));

    uint64_t spared = 0, plainly_new = 0, plainly_before = 0;
    for (int i = 0; i < 60000; i++) {
        Boxes b = some(i % 2);
        g_odd_off = i % 4 == 3; // then odd ones are tested four at a time
        const uint64_t slow = test(&b);
        const uint32_t plainly = (uint32_t)slow;
        assert(!(slow >> 32) || i % 4 == 1);
        if (i % 4 == 1) spared += slow >> 32, plainly_new += plainly;
        if (i % 4 == 3) plainly_before += plainly;
        right(&b);
        if (!(i % 2) && b.n_planes <= MOST_PLANES) assert(plainly == (b.n > 12 ? 0 : (b.n + 3) / 4 * 4)); // only when there are fewer
        if (i % 8 > 1) continue;
        g_ab_off = i / 8 % 3 == 0, g_way = 1, g_ab_planes = i / 8 % 5 == 0;
        b = some(i % 2), bg3_quick_boxes_frame();
        whole(&b);
        if (!g_ab_off) right(&b);
        else assert(g_got[0] == 0x12345678);
        b = some(i % 2), b.sized = 1, b.n = b.n / 4 * 4, b.n_planes = b.n_planes % 7 + 1;
        within(&b);
        if (!g_ab_off) right(&b);
        else assert(g_got[0] == 0x12345678);
    }
    printf("the game's way: %llu, before %llu; with odd ones all alike: %llu\n", (unsigned long long)plainly_new, (unsigned long long)plainly_before, (unsigned long long)spared);
    assert(spared > 100000 && plainly_new < plainly_before);
    g_odd_off = 0;
    // Both ways: the game's does it, and ours is compared with it.
    g_way = 2, g_ab_off = 0, g_did.wrong = 0;
    Boxes b;
    do b = some(0); while (b.n < 40 || b.n_planes < 2 || b.n_planes > 6);
    b.sized = 1, b.n = 40;
    within(&b), right(&b), assert(!g_did.wrong);
    memset(g_got, 0, sizeof g_got), whole(&b); // the stand-in tests nothing, so this has to be noticed
    uint32_t out = 0;
    for (uint32_t i = 0; i < b.n; i++) out += expected(&b, i) != 0;
    assert(out && g_did.wrong == out);
    // Neighbours and many planes, as in a view of the game: do planes get skipped at all? And with BOXES_TIME=1, what that gives.
    uint32_t skipped = 0, of = 0;
    for (int i = 0; i < 20000; i++) {
        b = some(0);
        if (b.n < 16 || b.n_planes < 6 || b.n_planes > 60) continue;
        Planes four[MOST_PLANES / 4];
        lay_out(four, &b, (int)b.n_planes);
        const uint64_t none = leave_out_none(four, (int)b.n_planes, &b, 0);
        for (int p = 0; p < b.n_planes; p++) of++, skipped += none >> p & 1;
        assert(!(none >> ((b.n_planes + 3) / 4 * 4)));
    }
    printf("planes skipped for the first sixteen: %u of %u\n", skipped, of);
    assert(skipped > of / 10);
    for (int planes = 6; getenv("BOXES_TIME") && planes <= 17; planes += 11) {
        double ms[2] = {0};
        for (int k = 0; k < 40; k++) {
            do b = some(0); while (b.n < 190 || b.n_planes < 1 || b.sized);
            for (int p = 0; p < planes; p++) for (int j = 0; j < 4; j++) for (int l = 0; l < 4; l++) g_planes[16 * p + 4 * j + l] = j == 3 ? 70 + (float)(p * 5) : (float)((p * 7 + j * 5) % 9 - 4) / 5;
            b.n_planes = planes;
            for (int turn = 0; turn < 20; turn++) {
                g_planes_off = turn & 1;
                const uint64_t t = os_monotonic_ns();
                for (int m = 0; m < 500; m++) test(&b);
                ms[turn & 1] += (double)(os_monotonic_ns() - t) / 1e6;
            }
        }
        printf("%d planes: %.1f ns for sixteen boxes, %.1f with all planes tested\n", planes, ms[0] * 1e6 / (40 * 10 * 500 * 12.), ms[1] * 1e6 / (40 * 10 * 500 * 12.));
    }
    puts("ok");
}
