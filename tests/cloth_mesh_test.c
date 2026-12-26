// The visible points of cloth: four at a time against one by one, and the hooks in a stand-in for the game's code.
#include "../runtime/src/cloth_mesh.c"
#include <assert.h>

static int g_test_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "mesh") && g_test_off; }
static uint32_t g_seed = 1;
static float any(float most) { // -most to most
    g_seed = g_seed * 1664525 + 1013904223;
    return ((float)(g_seed >> 8) / 8388608.f - 1) * most;
}
enum { SIM = 40, MOST = 2003 };
static Point point[MOST];
static uint16_t of[3 * MOST];
static float moved[3 * SIM], turns[4 * SIM], normals[3 * MOST], tangents[3 * MOST], at[3 * MOST], normal[3 * MOST];
static uint8_t out[STRIDE * MOST + 64];

static void turn_by(const float *q, const float *v, float *to) {
    float t[3], c[3];
    cross3(q, v, t);
    for (int k = 0; k < 3; k++) t[k] *= 2;
    cross3(q, t, c);
    for (int k = 0; k < 3; k++) to[k] = v[k] + q[3] * t[k] + c[k];
}
static void plain(int i, float *where, float *facing) { // the game's first loop
    float turn[4] = {0}, v[3];
    memcpy(where, point[i].at, 12), memset(facing, 0, 12);
    for (int k = 0; k < 3; k++) {
        const int from = of[3 * i + k];
        const float w = point[i].weight[k];
        if (from == 0xffff) continue;
        turn_by(turns + 4 * from, normals + 3 * i, v);
        for (int j = 0; j < 3; j++) where[j] += moved[3 * from + j] * w, facing[j] += v[j] * w;
        for (int j = 0; j < 4; j++) turn[j] += turns[4 * from + j] * w;
    }
    turn_by(turn, point[i].arm, v);
    for (int j = 0; j < 3; j++) where[j] += v[j];
}
static void fill(void) {
    for (int i = 0; i < SIM; i++) {
        float *q = turns + 4 * i, l = 0;
        for (int k = 0; k < 3; k++) moved[3 * i + k] = any(2);
        for (int k = 0; k < 4; k++) q[k] = any(1), l += q[k] * q[k];
        for (int k = 0; k < 4; k++) q[k] /= sqrtf(l);
    }
    for (int i = 0; i < MOST; i++) {
        for (int k = 0; k < 3; k++) {
            point[i].at[k] = any(1), point[i].arm[k] = any(0.1f), point[i].weight[k] = fabsf(any(1)), normals[3 * i + k] = any(1), tangents[3 * i + k] = any(1);
            of[3 * i + k] = g_seed >> 28 ? (uint16_t)((g_seed >> 10) % SIM) : 0xffff;
        }
    }
}
static int compare_all(int count, int *most, int *hands) { // how many are turned another way
    int wrong = 0;
    for (int i = 0; i < count; i++) {
        float where[3], facing[3], got[3];
        int16_t want[4], have[4];
        plain(i, where, facing);
        memcpy(got, out + STRIDE * i, 12), memcpy(have, out + STRIDE * i + 12, 8);
        for (int k = 0; k < 3; k++) assert(fabsf(got[k] - where[k]) < 3e-6f || (isnan(got[k]) && isnan(where[k])));
        one(facing, tangents + 3 * i, want);
        int far = 0;
        for (int k = 0; k < 4; k++) far = abs(want[k] - have[k]) > far ? abs(want[k] - have[k]) : far;
        if (far > *most) *most = far;
        wrong += far > 3, *hands += have[3] < 0;
        assert(have[3] != 0 || want[3] == 0); // 0 only for a point without a direction
    }
    return wrong;
}

static uint64_t g_code, g_stack[64];
static uint32_t g_looped;
static void walk(Piece *first, int pieces) { // the game's loop over the pieces, from where the first hook sits
    g_stack[0xc8 / 8] = (uint64_t)(uintptr_t)(first + pieces);
    register uint64_t x4 __asm__("x4") = (uint64_t)(uintptr_t)g_stack, x9 __asm__("x9") = g_code, x13 __asm__("x13") = (uint64_t)(uintptr_t)first;
    register uint64_t x14 __asm__("x14") = 14, x15 __asm__("x15") = (uint64_t)(uintptr_t)at, x12 __asm__("x12") = (uint64_t)(uintptr_t)normal, x3 __asm__("x3") = 3, x5 __asm__("x5") = 5;
    register uint64_t x11 __asm__("x11") = (uint64_t)(uintptr_t)&g_looped;
    __asm__ volatile("stp x29, x30, [sp, #-16]!\n blr x9\n ldp x29, x30, [sp], #16\n" : "+r"(x4), "+r"(x9), "+r"(x13), "+r"(x14), "+r"(x15), "+r"(x12), "+r"(x3), "+r"(x5), "+r"(x11)
                     :: "x0", "x1", "x2", "x6", "x7", "x8", "x10", "x16", "x17", "x22", "x23", "x30", "cc", "memory", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7",
                     "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31");
    assert(x13 == (uint64_t)(uintptr_t)(first + pieces) && x4 == (uint64_t)(uintptr_t)g_stack && x14 == 14 && x3 == 3 && x5 == 5);
}
int main(void) {
    int most = 0, hands = 0, odd;
    for (int round = 0; round < 200; round++) {
        fill();
        const int count = round < 9 ? round : MOST - round % 7;
        memset(out, 0xee, sizeof out);
        bg3_cloth_mesh(point, of, count, moved, turns, normals, tangents, at, normal, out);
        assert(!(odd = compare_all(count, &most, &hands)));
        for (int k = 0; k < 64; k++) assert(out[STRIDE * count + k] == 0xee); // nothing behind the end
    }
    printf("at most %d steps of 32767 apart\n", most);
    // Points out of the ordinary, alone and among others: no direction, the tangent along the normal or nearly, far too long, not a number.
    static const float strange[][6] = {{0, 0, 0, 1, 0, 0}, {0, 1, 0, 0, 0, 0}, {0, 1, 0, 0, 1, 0}, {0, 1, 0, 0, -3, 0}, {0, 1, 0, 1e-4f, 1, 0}, {0, 1, 0, 3e-7f, 1, 0}, {0.3f, 0.2f, 0.5f, 0.3000001f, 0.2f, 0.5f},
                                       {1e18f, 0, 0, 0, 1e18f, 0}, {0, 1e-9f, 0, 1, 0, 0}, {NAN, 0, 0, 1, 0, 0}, {0, 0, -1, 1, 0, 0}, {0, 0, 1, 1, 0, 0}, {0, 1, 0, 0, 0, 1}, {1, 0, 0, 0, 1, 0}, {-1, 0, 0, 0, -1, 0}};
    enum { STRANGE = sizeof strange / sizeof *strange };
    fill();
    for (int i = 0; i < 4 * STRANGE; i++) if (i % 4 == i / 4 % 4 || i >= 4 * STRANGE - 4) {
        memcpy(normals + 3 * i, strange[i / 4], 12), memcpy(tangents + 3 * i, strange[i / 4] + 3, 12);
        for (int k = 0; k < 3; k++) of[3 * i + k] = k ? 0xffff : 0, point[i].weight[k] = 1;
    }
    turns[0] = turns[1] = turns[2] = 0, turns[3] = 1;
    bg3_cloth_mesh(point, of, 4 * STRANGE, moved, turns, normals, tangents, at, normal, out);
    for (int i = 0; i < 4 * STRANGE; i++) {
        int16_t want[4], have[4];
        one(normal + 3 * i, tangents + 3 * i, want), memcpy(have, out + STRIDE * i + 12, 8);
        int same = 1;
        for (int k = 0; k < 4; k++) same &= abs(want[k] - have[k]) < 4;
        if (!same) printf("point %d: %d %d %d %d, one by one %d %d %d %d\n", i, have[0], have[1], have[2], have[3], want[0], want[1], want[2], want[3]);
        assert(same);
    }

    // The hooks.
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{0x140001000, 0, 0}, {MESH, 0x40, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    enum { SIZE = 0x4000 };
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    const uint64_t runs = (uint64_t)(uintptr_t)code.exec;
    uint8_t *w = (uint8_t *)code.rw + 0x40;
    const uint32_t nop = 0xd503201f;
    for (int i = 0; i < 0x3000; i += 4) memcpy(w + i, &nop, 4);
    assert(!bg3_cloth_mesh_code(meta, 2, code.rw, SIZE, runs));
    setenv("BG3_QUICK_CLOTH", "1", 1);
    assert(!bg3_cloth_mesh_code(meta, 2, code.rw, SIZE, runs));
    memcpy(w + BEGIN, begin, sizeof begin), memcpy(w + DONE, done, sizeof done);
    assert(!bg3_cloth_mesh_code(meta, 2, code.rw, SIZE, runs) && !memcmp(w + BEGIN, begin, sizeof begin)); // one of three is missing
    memcpy(w + END, end, sizeof end);
    assert(!bg3_cloth_mesh_code(meta, 1, code.rw, SIZE, runs) && !bg3_cloth_mesh_code(meta, 2, code.rw, 0x1700, runs));
    assert(bg3_cloth_mesh_code(meta, 2, code.rw, SIZE, runs) && memcmp(w + BEGIN, begin, 16) && !memcmp(w + GOES_ON, begin + 4, 12));
    // The game's own loops: one more in [x11], then to their end. At the end of a piece back to the first hook, or out.
    const uint32_t own[] = {0xb9400160 /* ldr w0, [x11] */, 0x11000400 /* add w0, w0, #1 */, 0xb9000160 /* str w0, [x11] */, 0x14000000 | (DONE - GOES_ON - 12) / 4};
    const uint32_t next = 0x14000000 | (((BEGIN - NEXT) / 4) & 0x3ffffff), over = 0xd65f03c0;
    memcpy(w + GOES_ON, own, sizeof own), memcpy(w + NEXT, &next, 4), memcpy(w + LAST, &over, 4);
    for (int i = 0; i < 4; i++) memcpy(w + DONE + 4 * i, &nop, 4);
    assert(!os_code_seal(&code));
    g_code = runs + 0x40 + BEGIN;

    fill();
    static Shape shape;
    shape.normal = normals, shape.tangent = tangents;
    static struct { uint8_t a[8]; const uint16_t *of; } follows;
    static struct { uint8_t a[0x28]; const Shape *shape; } mesh;
    follows.of = of, mesh.shape = &shape;
    static Piece pieces[3];
    for (int i = 0; i < 3; i++) pieces[i].follows = (const void *)&follows, pieces[i].mesh = (const void *)&mesh, pieces[i].point = point, pieces[i].count = 101, pieces[i].out = out;
    const float *a = moved, *b = turns;
    memcpy((uint8_t *)g_stack + 0xb0, &a, 8), memcpy((uint8_t *)g_stack + 0xa0, &b, 8);
    memset(out, 0, sizeof out), walk(pieces, 3);
    assert(!g_looped && !compare_all(101, &most, &hands) && g_took[0].pieces == 3 && g_took[0].points == 303 && !g_took[1].pieces);
    g_test_off = 1, bg3_cloth_mesh_frame(), memset(out, 0, sizeof out), walk(pieces, 2);
    assert(g_looped == 2 && !out[0] && !out[13] && g_took[1].pieces == 2); // left to the game
    g_test_off = 0, bg3_cloth_mesh_frame(), walk(pieces, 1), assert(g_looped == 2);
    // Compared: the stand-in leaves what is there.
    g_how = 2, walk(pieces, 1), assert(g_looped == 3 && g_check.points == 101 && !g_check.far && !g_check.turned);
    out[STRIDE * 5 + 3] ^= 0x40, walk(pieces, 1), assert(g_check.points == 202 && g_check.far == 1 && !g_check.turned);
    for (int i = 2; i < 300; i++) bg3_cloth_mesh_frame();
    assert(!g_took[0].ns && !g_took[1].points);

    // How long it takes, and how long one by one.
    const uint64_t t0 = os_monotonic_ns();
    for (int i = 0; i < 500; i++) bg3_cloth_mesh(point, of, MOST, moved, turns, normals, tangents, at, normal, out);
    const uint64_t t1 = os_monotonic_ns();
    int16_t q[4];
    float where[3], facing[3];
    volatile int keep = 0;
    for (int i = 0; i < 500; i++) for (int k = 0; k < MOST; k++) plain(k, where, facing), one(facing, tangents + 3 * k, q), keep += q[0];
    printf("%.1f ns per point, one by one %.1f\nok\n", (double)(t1 - t0) / 500 / MOST, (double)(os_monotonic_ns() - t1) / 500 / MOST);
}
