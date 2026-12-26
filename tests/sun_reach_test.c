// The sun's shadow maps up to a distance: with cameras and suns of all directions, whatever throws a shadow into the picture up to
// there has to stay, and what misses it by more than the margin has to go. Then the hook, with a stand-in for the game's function
// with the same instructions: every register has to come out as it went in, but for those that the replaced instructions load.
#include "../platform/os/os.h"
#include "../runtime/src/sun_reach.c"
#include <assert.h>

static int g_ab_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "reach") && g_ab_off; }

static uint64_t g_seed = 1;
static float random_to(float most) { // -most to most
    g_seed = g_seed * 6364136223846793005u + 1442695040888963407u;
    return ((float)(g_seed >> 40) / 8388608.0f - 1) * most;
}
static void direction(float *a) {
    do for (int k = 0; k < 3; k++) a[k] = random_to(1);
    while (dot(a, a) < 0.1f || dot(a, a) > 1 || !unit(a));
}
typedef struct { float eye[3], ahead[3], right[3], up[3], wide, high, plane[6][4]; } Camera;
static void put(float *plane, const float *n, const float *through, float by) {
    memcpy(plane, n, 12), assert(unit(plane)), plane[3] = by - dot(plane, through);
}
static Camera camera(void) { // the order of the six as in the game, or any other
    Camera c;
    direction(c.ahead);
    do direction(c.up), cross(c.ahead, c.up, c.right); while (!unit(c.right) || fabsf(dot(c.ahead, c.up)) > 0.9f);
    cross(c.right, c.ahead, c.up), assert(unit(c.up));
    for (int k = 0; k < 3; k++) c.eye[k] = random_to(300);
    c.wide = 0.7f + random_to(0.4f), c.high = c.wide * 0.5625f;
    float n[4][3], far[3];
    for (int k = 0; k < 3; k++) {
        n[0][k] = c.right[k] + c.wide * c.ahead[k], n[1][k] = -c.right[k] + c.wide * c.ahead[k];
        n[2][k] = c.up[k] + c.high * c.ahead[k], n[3][k] = -c.up[k] + c.high * c.ahead[k], far[k] = -c.ahead[k];
    }
    int at[6] = {0, 1, 2, 3, 4, 5};
    for (int i = 5; i; i--) {
        const int k = (int)(fabsf(random_to(0.999f)) * (float)(i + 1)), t = at[i];
        at[i] = at[k], at[k] = t;
    }
    for (int i = 0; i < 4; i++) put(c.plane[at[i]], n[i], c.eye, 0);
    put(c.plane[at[4]], far, c.eye, 1500), put(c.plane[at[5]], c.ahead, c.eye, -0.1f);
    return c;
}
// How far the shadow of a point stays outside of the pyramid at least, by the plane that it is furthest behind; under 0: it is in.
static float misses(const Camera *c, const float *p, const float *light, float reach) {
    float least = 1e9f;
    const float d[3] = {p[0] - c->eye[0], p[1] - c->eye[1], p[2] - c->eye[2]};
    // Along the light each of the five sides gives a limit, so the best place is where two of them meet; trying many is enough here.
    const float x0 = dot(d, c->right), y0 = dot(d, c->up), z0 = dot(d, c->ahead), x1 = dot(light, c->right), y1 = dot(light, c->up), z1 = dot(light, c->ahead);
    const float a = 1 / sqrtf(1 + c->wide * c->wide), b = 1 / sqrtf(1 + c->high * c->high);
    const float at0[5] = {(-x0 - c->wide * z0) * a, (x0 - c->wide * z0) * a, (-y0 - c->high * z0) * b, (y0 - c->high * z0) * b, z0 - reach};
    const float by[5] = {(-x1 - c->wide * z1) * a, (x1 - c->wide * z1) * a, (-y1 - c->high * z1) * b, (y1 - c->high * z1) * b, z1};
    float when[21] = {0};
    int n = 1;
    for (int i = 0; i < 5; i++) {
        for (int k = i + 1; k < 5; k++) if (fabsf(by[i] - by[k]) > 1e-6f) when[n++] = (at0[k] - at0[i]) / (by[i] - by[k]);
    }
    for (int i = 0; i < n; i++) {
        if (!(when[i] >= 0)) continue;
        float most = -1e9f;
        for (int k = 0; k < 5; k++) most = fmaxf(most, at0[k] + when[i] * by[k]);
        least = fminf(least, most);
    }
    return least;
}
static void all_directions(void) {
    uint32_t in = 0, out = 0, beside = 0, sun_in_picture = 0;
    for (int i = 0; i < 4000; i++) {
        const Camera c = camera();
        const float reach = i % 3 ? 40 : 1000;
        float light[3], to[9][4], point[5][3];
        direction(light);
        const int n = around((const float (*)[4])c.plane, light, reach, to, point);
        assert(n >= 0 && n <= 6);
        if (!n) { // only if the light comes out of the picture's middle: then the pyramid pulled out has no end anywhere
            sun_in_picture++;
            for (int k = 0; k < 6; k++) if (fabsf(dot(c.plane[k], c.ahead)) < 0.999f) assert(dot(c.plane[k], light) < 1e-3f);
            continue;
        }
        for (int q = 0; q < 200; q++) {
            float p[3];
            for (int k = 0; k < 3; k++) p[k] = c.eye[k] + c.ahead[k] * reach / 2 + random_to(reach * 1.5f);
            const float miss = misses(&c, p, light, reach);
            int kept = 1, sides = 1;
            for (int k = 0; k < n; k++) kept &= dot(to[k], p) + to[k][3] > 0;
            for (int k = 0; k < 6; k++) if (fabsf(dot(c.plane[k], c.ahead)) < 0.999f && dot(c.plane[k], light) <= 0) sides &= dot(c.plane[k], p) + c.plane[k][3] > 0;
            if (miss < -0.01f) assert(kept), in++; // its shadow falls into the picture
            else if (miss > 12 * MARGIN) assert(!kept || !sides), out++; // near a sharp corner the margin reaches further
            beside += !kept && sides;
        }
    }
    assert(in > 10000 && out > 100000 && beside > 10000 && sun_in_picture < 400);
}

static OsCode g_place;
static uint64_t g_code, g_in[16], g_out[16], g_stack[64];
static double g_vin[32][2], g_vout[32][2];
static void call(void) {
    const uint64_t all[5] = {(uint64_t)(uintptr_t)g_in, (uint64_t)(uintptr_t)g_out, (uint64_t)(uintptr_t)g_vin, (uint64_t)(uintptr_t)g_vout, g_code};
    register const uint64_t *of __asm__("x0") = all;
    __asm__ volatile(
        "stp x29, x30, [sp, #-16]!\n"
        "ldp x19, x20, [%0]\n ldp x21, x24, [%0, #16]\n ldr x25, [%0, #32]\n"
        "ld1 {v0.2d, v1.2d, v2.2d, v3.2d}, [x21], #64\n ld1 {v4.2d, v5.2d, v6.2d, v7.2d}, [x21], #64\n"
        "ld1 {v8.2d, v9.2d, v10.2d, v11.2d}, [x21], #64\n ld1 {v12.2d, v13.2d, v14.2d, v15.2d}, [x21], #64\n"
        "ldp x0, x1, [x19]\n ldp x2, x3, [x19, #16]\n ldp x4, x5, [x19, #32]\n ldp x6, x7, [x19, #48]\n"
        "ldp x8, x9, [x19, #64]\n ldp x10, x11, [x19, #80]\n ldp x12, x13, [x19, #96]\n ldp x14, x15, [x19, #112]\n"
        "blr x25\n"
        "stp x0, x1, [x20]\n stp x2, x3, [x20, #16]\n stp x4, x5, [x20, #32]\n stp x6, x7, [x20, #48]\n"
        "stp x8, x9, [x20, #64]\n stp x10, x11, [x20, #80]\n stp x12, x13, [x20, #96]\n stp x14, x15, [x20, #112]\n"
        "st1 {v0.2d, v1.2d, v2.2d, v3.2d}, [x24], #64\n st1 {v4.2d, v5.2d, v6.2d, v7.2d}, [x24], #64\n"
        "st1 {v8.2d, v9.2d, v10.2d, v11.2d}, [x24], #64\n st1 {v12.2d, v13.2d, v14.2d, v15.2d}, [x24], #64\n"
        "ldp x29, x30, [sp], #16\n"
        : "+r"(of)
        : : "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x19", "x20", "x21",
          "x22", "x23", "x24", "x25", "x26", "x27", "x28", "x30", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12",
          "v13", "v14", "v15", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31", "cc", "memory");
}
static void sets_up(const Camera *c, Map *m, const float *light) {
    float stack[12] = {light[2], 1, 2, 3, 4, 5, 6, 7, light[0], light[1], 10, 11};
    memcpy(g_stack, stack, sizeof stack);
    for (int i = 0; i < 16; i++) g_in[i] = 0x1111111111111111u * (unsigned)i;
    for (int i = 0; i < 32; i++) g_vin[i][0] = i + 0.5, g_vin[i][1] = -i;
    g_in[0] = (uint64_t)(uintptr_t)c->plane, g_in[4] = (uint64_t)(uintptr_t)g_stack, g_in[5] = (uint64_t)(uintptr_t)m;
    call();
    assert(!memcmp(g_in, g_out, sizeof g_in));
    for (int i = 0; i < 16; i++) assert(i == 1 || i == 2 || i == 4 || i == 5 || !memcmp(g_vin[i], g_vout[i], 16));
    float is[4][4];
    memcpy(is[0], g_vout[1], 16), memcpy(is[1], g_vout[2], 16), memcpy(is[2], g_vout[4], 16), memcpy(is[3], g_vout[5], 16);
    assert(is[0][0] == c->plane[0][1] && is[1][0] == c->plane[0][0] && !memcmp(is[2], stack, 16) && !memcmp(is[3], stack + 8, 16));
}
static Map g_map;
static void square(const Camera *c, const float *light, float half) { // the six sides of a map around what lies ahead
    float a[3], b[3], middle[3];
    cross(light, fabsf(light[1]) < 0.9f ? (const float[3]){0, 1, 0} : (const float[3]){1, 0, 0}, a), assert(unit(a)), cross(light, a, b);
    for (int k = 0; k < 3; k++) middle[k] = c->eye[k] + 40 * c->ahead[k];
    const float *const axis[3] = {a, b, light};
    for (int i = 0; i < 6; i++) {
        float n[3];
        for (int k = 0; k < 3; k++) n[k] = i % 2 ? -axis[i / 2][k] : axis[i / 2][k];
        put(g_map.plane[i], n, middle, i < 4 ? half : 90);
    }
    g_map.n = 6;
}
int main(void) {
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{0x140001000, 0, 0}, {SETS_UP, 0x40, 0}};
    enum { SIZE = 0x4000 };
    memcpy(meta + HEADER, f, sizeof f);
    assert(!os_code_alloc(&g_place, SIZE));
    uint32_t *const here = (uint32_t *)(void *)((uint8_t *)g_place.rw + 0x40 + PLANES_AT);
    const uint64_t runs = (uint64_t)(uintptr_t)g_place.exec;
#define PUT() bg3_sun_reach_code(meta, 2, g_place.rw, SIZE, runs)
    for (int i = 0; i < SIZE / 4; i++) ((uint32_t *)g_place.rw)[i] = 0xd503201f; // nop
    assert(!PUT()); // nobody asked for it
    setenv("BG3_SUN_REACH", "40", 1), assert(!PUT() && here[0] == 0xd503201f); // something else is there
    memcpy(here, planes_here, sizeof planes_here), here[15]++, assert(!PUT() && here[0] == planes_here[0]); // nearly the same isn't enough
    here[15]--;
    static const char *const wrong[] = {"0", "", "19", "1001", "-40", "x", "nan"};
    for (int i = 0; i < 7; i++) setenv("BG3_SUN_REACH", wrong[i], 1), assert(!PUT() && here[0] == planes_here[0]);
    bg3_sun_reach_frame(); // does nothing then
    all_directions();
    setenv("BG3_SUN_REACH", "40", 1), assert(PUT() && here[0] != planes_here[0]);
    here[4] = 0xd65f03c0; // ret
    assert(!os_code_seal(&g_place));
    g_code = runs + 0x40 + PLANES_AT;

    uint32_t fewer = 0, no_room = 0;
    for (int i = 0; i < 2000; i++) {
        const Camera c = camera();
        float light[3];
        direction(light), square(&c, light, 85), g_map.draws = 100, g_map.index = i % 2;
        float to[9][4], point[5][3];
        const int n = around((const float (*)[4])c.plane, light, 40, to, point);
        const Map before = g_map;
        g_ab_off = i % 4 == 3, bg3_sun_reach_frame(), sets_up(&c, &g_map, light);
        if (g_ab_off || !n) { assert(!memcmp(&before, &g_map, sizeof before)); continue; }
        fewer += g_map.n < 6 + (unsigned)n, no_room += g_map.n == MOST;
        assert(g_map.n >= (unsigned)n + 2 && g_map.n <= MOST && !memcmp(g_map.plane[g_map.n - 1], to[n - 1], 16));
        for (int q = 0; q < 50; q++) { // whatever throws a shadow into the picture stays, if it was in before
            float p[3];
            for (int k = 0; k < 3; k++) p[k] = c.eye[k] + c.ahead[k] * 20 + random_to(80);
            int was = 1, is = 1;
            for (int k = 0; k < 6; k++) was &= dot(before.plane[k], p) + before.plane[k][3] > 0;
            for (unsigned k = 0; k < g_map.n; k++) is &= dot(g_map.plane[k], p) + g_map.plane[k][3] > 0;
            if (was && misses(&c, p, light, 40) < -0.01f) assert(is);
        }
    }
    assert(fewer > 1000 && !no_room);
    // What finds no room is left out, and nothing is written behind the list.
    Camera c = camera();
    const float down[3] = {0, -1, 0};
    uint32_t full = 0;
    for (int i = 0; i < 300; i++) {
        c = camera(), square(&c, down, 5);
        for (int k = 6; k < 10; k++) memcpy(g_map.plane[k], g_map.plane[4], 16); // along the light, so none of these is taken out
        g_map.n = 10, g_map.c[0] = 77, g_ab_off = 0, bg3_sun_reach_frame(), sets_up(&c, &g_map, down);
        assert(g_map.n >= 6 && g_map.n <= MOST && g_map.c[0] == 77), full += g_map.n == MOST;
    }
    assert(full > 10);
    // Planes that aren't a picture's leave everything as it was.
    square(&c, down, 85);
    Camera flat = c;
    for (int k = 0; k < 4; k++) flat.plane[2][k] = flat.plane[1][k];
    const Map before = g_map;
    sets_up(&flat, &g_map, down), assert(!memcmp(&before, &g_map, sizeof before));
    const float nowhere[3] = {0, 0, 0};
    sets_up(&c, &g_map, nowhere), assert(!memcmp(&before, &g_map, sizeof before));
    for (int i = 0; i < 300; i++) bg3_sun_reach_frame();
    assert(!g_did[0].maps[0] && !g_did[1].draws[0]);
    puts("ok");
}
