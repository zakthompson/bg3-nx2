// Each of the sun's shadow maps is a square around a part of what the camera sees, and the game draws everything into it that lies
// in the square or between it and the sun. Of the planes that bound the picture it uses those that face away from the sun, as what
// is behind them throws its shadow even further away. That leaves in a lot whose shadow never falls into the picture: beside it,
// where the planes would be that touch the picture's edges and run along the light, and beyond it. The game plans its two maps for
// 40 m from the camera (at 7 and 40 m one ends), but the square of the second is 85 m wide and reaches far beyond that. The
// shaders use it as far as it goes.
//
//   BG3_SUN_REACH=<metres>  20 to 1000: up to this distance, measured along the direction of view, every shadow is complete; what
//                           would only throw one further away is left out. From about 85 on nothing changes in the picture. With
//                           BG3_AB=reach:<seconds> in turns with the game's own way.
//
// On the Mac in Act 3 40 left out 17 to 55% of the second map's things in most directions, most where it had the most (1,421 instead
// of 3,196), and no shadow was missing in any picture that was compared.
//
// The space that matters is a pyramid: the eye and the picture's corners at that distance. All that can throw a shadow into it lies
// in the pyramid pulled out towards the sun. Its sides are those of the pyramid that face away from the sun, and a plane along the
// light through each edge between one of these and one that doesn't. The game adds the picture's own; this adds the rest, MARGIN
// further out, as a shadow is soft and is looked up a little beside its place. They go into the list of planes that the game makes
// for each map, so what is outside falls out in the first test, the one for the cells of the level, and never comes into any list.
//
// The list has room for 11. The game puts in the six sides of the map first, and up to four of the picture later if there is room.
// Sides of the square outside of which nothing is left anyway are taken out before.
//
// The hook sits where the game has just fetched the planes of the picture and knows the direction of the light.
#include "sun_reach.h"
#include "vk_ab.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, PLANES_AT = 0x154c, MAPS = 4, MOST = 11 };
static const float MARGIN = 0.5f; // metres; a texel of the second map is 0.08
static const uint64_t SETS_UP = 0x142935d60; // (rdi: the sun's shadows) makes the maps of a frame and adds their jobs
static const uint32_t planes_here[16] = {
    0x3dc00885 /* ldr q5, [x4, #32] */, 0xbd400002 /* ldr s2, [x0] */, 0xbd400401 /* ldr s1, [x0, #4] */, 0x3dc00084 /* ldr q4, [x4] */,
    0xbd400806 /* ldr s6, [x0, #8] */, 0x6e231c63, 0x4e8568a0, 0x1e250842, 0x1e2408c6, 0x1e200821, 0x1e212842, 0x1e2228c6, 0x1e262060 /* fcmp s3, s6 */,
    0x5400014b /* b.lt */, 0xf94170a1 /* ldr x1, [x5, #736] */, 0xf100283f /* cmp x1, #10 */};

typedef struct {
    uint8_t a[0x1f4];
    uint32_t index; // 0: the map for what is near
    uint8_t b[0x38];
    float plane[MOST][4]; // x y z d; inside is where x*X + y*Y + z*Z + d > 0
    uint64_t n;
    uint8_t c[0x20c];
    uint32_t draws; // in its list
} Map;
_Static_assert(__builtin_offsetof(Map, plane) == 0x230 && __builtin_offsetof(Map, n) == 0x2e0 && __builtin_offsetof(Map, draws) == 0x4f4, "");

uint64_t bg3_reach_on;
static float g_reach;
static int g_off;
static struct { uint32_t maps[2], none, no_room; uint64_t draws[2]; } g_did[MAPS]; // [1]: the game's way
extern char bg3_reach_hook[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define LOAD(r, s) "adrp x16, _" s "@PAGE\n ldr " r ", [x16, _" s "@PAGEOFF]\n"
#else
#define SYM(s) s
#define LOAD(r, s) "adrp x16, " s "\n ldr " r ", [x16, :lo12:" s "]\n"
#endif
// The game's registers are in x0 to x15 and v0 to v15, of which a C function may change most; so all are kept. x16, x17, x22
// and x23 are the translator's own and free here.
#define KEEP                                                                                                                       \
    "sub sp, sp, #656\n"                                                                                                           \
    "stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n stp x8, x9, [sp, #64]\n"           \
    "stp x10, x11, [sp, #80]\n stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n str x30, [sp, #128]\n"                         \
    "stp q0, q1, [sp, #144]\n stp q2, q3, [sp, #176]\n stp q4, q5, [sp, #208]\n stp q6, q7, [sp, #240]\n"                          \
    "stp q8, q9, [sp, #272]\n stp q10, q11, [sp, #304]\n stp q12, q13, [sp, #336]\n stp q14, q15, [sp, #368]\n"                    \
    "stp q16, q17, [sp, #400]\n stp q18, q19, [sp, #432]\n stp q20, q21, [sp, #464]\n stp q22, q23, [sp, #496]\n"                  \
    "stp q24, q25, [sp, #528]\n stp q26, q27, [sp, #560]\n stp q28, q29, [sp, #592]\n stp q30, q31, [sp, #624]\n"
#define BRING_BACK                                                                                                                 \
    "ldp q0, q1, [sp, #144]\n ldp q2, q3, [sp, #176]\n ldp q4, q5, [sp, #208]\n ldp q6, q7, [sp, #240]\n"                          \
    "ldp q8, q9, [sp, #272]\n ldp q10, q11, [sp, #304]\n ldp q12, q13, [sp, #336]\n ldp q14, q15, [sp, #368]\n"                    \
    "ldp q16, q17, [sp, #400]\n ldp q18, q19, [sp, #432]\n ldp q20, q21, [sp, #464]\n ldp q22, q23, [sp, #496]\n"                  \
    "ldp q24, q25, [sp, #528]\n ldp q26, q27, [sp, #560]\n ldp q28, q29, [sp, #592]\n ldp q30, q31, [sp, #624]\n"                  \
    "ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n ldp x8, x9, [sp, #64]\n"           \
    "ldp x10, x11, [sp, #80]\n ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n ldr x30, [sp, #128]\n"                         \
    "add sp, sp, #656\n"
// x0: the planes of the picture, x4: the game's stack with the direction of the light, x5: the map.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_reach_hook") "\n" SYM("bg3_reach_hook") ":\n"
        KEEP "mov x1, x5\n mov x2, x4\n bl " SYM("bg3_reach_add") "\n" BRING_BACK
        "ldr q5, [x4, #32]\n ldr s2, [x0]\n ldr s1, [x0, #4]\n ldr q4, [x4]\n" LOAD("x16", "bg3_reach_on") "br x16\n");

static float dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void cross(const float *a, const float *b, float *out) {
    out[0] = a[1] * b[2] - a[2] * b[1], out[1] = a[2] * b[0] - a[0] * b[2], out[2] = a[0] * b[1] - a[1] * b[0];
}
static int unit(float *a) { // 0: it has no direction
    const float l = sqrtf(dot(a, a));
    for (int k = 0; k < 3; k++) a[k] /= l;
    return l > 1e-4f && l < 1e6f;
}
// The eye and the picture's corners at a distance. All six planes of the picture point inwards: four sides that meet in the eye,
// and two that are opposite to each other, near and far. Neighbouring corners follow each other. 0: it isn't such a picture.
static int pyramid(const float (*picture)[4], float reach, float (*point)[3], const float **side, float *ahead) {
    int sides = 0, others = 0;
    for (int i = 0; i < 6; i++) {
        int opposite = 0;
        for (int k = 0; k < 6; k++) opposite |= k != i && dot(picture[i], picture[k]) < -0.9999f;
        if (!(fabsf(dot(picture[i], picture[i]) - 1) < 1e-3f)) return 0;
        if (opposite) memcpy(ahead, picture[i], 12), others++;
        else if (sides < 4) side[sides++] = picture[i];
        else return 0;
    }
    if (sides != 4 || others != 2) return 0;
    float middle[3] = {0};
    for (int i = 0; i < 4; i++) for (int k = 0; k < 3; k++) middle[k] += side[i][k];
    if (dot(ahead, middle) < 0) for (int k = 0; k < 3; k++) ahead[k] = -ahead[k];
    // Of the other three, two are neighbours of the first; the one across comes third.
    for (int i = 1; i < 4; i++) {
        float r[3];
        cross(side[0], side[i], r);
        const float a = dot(side[i == 1 ? 2 : 1], r), b = dot(side[i == 3 ? 2 : 3], r);
        if (a * b > 0 && fabsf(a) > 1e-4f && fabsf(b) > 1e-4f) continue;
        const float *t = side[2];
        side[2] = side[i], side[i] = t;
        break;
    }
    float bc[3], ca[3], ab[3];
    cross(side[1], side[2], bc), cross(side[2], side[0], ca), cross(side[0], side[1], ab);
    const float volume = dot(side[0], bc);
    if (!(fabsf(volume) > 1e-4f)) return 0;
    for (int k = 0; k < 3; k++) point[0][k] = -(side[0][3] * bc[k] + side[1][3] * ca[k] + side[2][3] * ab[k]) / volume;
    if (!(fabsf(dot(side[3], point[0]) + side[3][3]) < 0.1f)) return 0;
    for (int i = 0; i < 4; i++) {
        float r[3];
        cross(side[i], side[(i + 1) % 4], r);
        float along = dot(r, ahead);
        if (!(fabsf(along) > 1e-4f)) return 0;
        for (int k = 0; k < 3; k++) r[k] *= reach / along, point[1 + i][k] = point[0][k] + r[k];
        for (int k = 0; k < 4; k++) if (!(dot(side[k], r) > -1e-3f * reach)) return 0; // outside: the order isn't right
    }
    return 1;
}
// The planes around all that can throw a shadow into the pyramid, into `to`, without its sides: those that count the game adds
// itself. 0: it isn't understood.
static int around(const float (*picture)[4], const float *sun, float reach, float (*to)[4], float (*point)[3]) {
    const float *side[4];
    float ahead[3], light[3] = {sun[0], sun[1], sun[2]};
    if (!(fabsf(dot(light, light) - 1) < 0.01f) || !unit(light) || !pyramid(picture, reach, point, side, ahead)) return 0;
    int n = 0;
    if (dot(ahead, light) >= 0) { // the far end
        for (int k = 0; k < 3; k++) to[n][k] = -ahead[k];
        to[n][3] = dot(ahead, point[1]) + MARGIN, n++;
    }
    for (int e = 0; e < 8; e++) { // the edges: from the eye to each corner, and from each corner to the next
        const float *a = e < 4 ? point[0] : point[e - 3], *b = e < 4 ? point[1 + e] : point[1 + (e - 3) % 4];
        float along[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, normal[3];
        if (!unit(along)) return 0;
        cross(along, light, normal);
        if (!unit(normal)) continue; // the light runs along the edge
        float least = 0, most = 0;
        for (int i = 0; i < 5; i++) {
            const float d[3] = {point[i][0] - a[0], point[i][1] - a[1], point[i][2] - a[2]}, s = dot(normal, d);
            least = fminf(least, s), most = fmaxf(most, s);
        }
        if (least < -0.001f && most > 0.001f) continue; // it cuts through the pyramid
        for (int k = 0; k < 3; k++) to[n][k] = most > 0.001f ? normal[k] : -normal[k];
        to[n][3] = MARGIN - dot(to[n], a), n++;
    }
    return n;
}
__attribute__((used)) void bg3_reach_add(const float (*picture)[4], Map *m, const float *stack) {
    const float light[3] = {stack[8], stack[9], stack[0]};
    float found[9][4], point[5][3];
    const int of = m->index < MAPS ? (int)m->index : MAPS - 1, off = __atomic_load_n(&g_off, __ATOMIC_RELAXED);
    const int n = around(picture, light, g_reach, found, point);
#define COUNT(what, by) __atomic_fetch_add(&g_did[of].what, by, __ATOMIC_RELAXED)
    COUNT(maps[off], 1), COUNT(draws[off], m->draws); // those of the last frame, as nothing has emptied its list yet
    if (!n) COUNT(none, 1);
    if (off || !n || m->n > MOST) return;
    uint64_t left = 0;
    for (uint64_t i = 0; i < m->n; i++) { // a side of the square that has the whole pyramid inside
        const float *p = m->plane[i];
        int spare = fabsf(dot(p, light)) < 0.001f;
        for (int k = 0; k < 5; k++) spare &= dot(p, point[k]) + p[3] > MARGIN;
        if (!spare) memmove(m->plane[left++], p, 16);
    }
    m->n = left;
    for (int i = 0; i < n; i++) {
        if (m->n == MOST) COUNT(no_room, 1);
        else memcpy(m->plane[m->n++], found[i], 16);
    }
}

int bg3_sun_reach_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_SUN_REACH");
    const float reach = e ? strtof(e, NULL) : 0;
    if (!e || !*e || !strcmp(e, "0")) return 0;
    if (!(reach >= 20 && reach <= 1000)) {
        fprintf(stderr, "[reach] BG3_SUN_REACH=%s isn't 20 to 1000; the sun's shadows stay as they were\n", e);
        return 0;
    }
    const Fn *f = (const Fn *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != SETS_UP) i++;
    const uint64_t at = i < fns ? (uint64_t)f[i].off + PLANES_AT : 0;
    if (i == fns || at + sizeof planes_here > code_size || memcmp(code + at, planes_here, sizeof planes_here)) {
        fprintf(stderr, "[reach] the game's code isn't what was expected; the sun's shadows stay as they were\n");
        return 0;
    }
    g_reach = reach, bg3_reach_on = runs_at + at + 16;
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t to = (uint64_t)(uintptr_t)bg3_reach_hook;
    memcpy(code + at, jump, 8), memcpy(code + at + 8, &to, 8);
    fprintf(stderr, "[reach] the sun's shadow maps leave out what throws no shadow into the picture up to %g m from the camera\n", reach);
    return 1;
}
void bg3_sun_reach_frame(void) {
    static uint32_t frame;
    if (!(g_reach > 0)) return;
    __atomic_store_n(&g_off, bg3_ab_off("reach"), __ATOMIC_RELAXED);
    if (++frame % 300) return;
    char text[600];
    int l = snprintf(text, sizeof text, "[reach] 300 frames;");
    for (int m = 0; m < MAPS; m++) {
#define TAKE(what) __atomic_exchange_n(&g_did[m].what, 0, __ATOMIC_RELAXED)
        const uint32_t maps[2] = {TAKE(maps[0]), TAKE(maps[1])}, none = TAKE(none), no_room = TAKE(no_room);
        const uint64_t draws[2] = {TAKE(draws[0]), TAKE(draws[1])};
        if (!maps[0] && !maps[1]) continue;
        l += snprintf(text + l, sizeof text - (size_t)l, " map %d:", m);
        if (maps[0]) l += snprintf(text + l, sizeof text - (size_t)l, " %.0f things drawn in %u frames,", (double)draws[0] / maps[0], maps[0]);
        if (maps[1]) l += snprintf(text + l, sizeof text - (size_t)l, " %.0f in %u the game's way,", (double)draws[1] / maps[1], maps[1]);
        l += snprintf(text + l, sizeof text - (size_t)l, " %u times not understood, %u planes had no room;", none, no_room);
    }
    fprintf(stderr, "%s\n", text);
}
