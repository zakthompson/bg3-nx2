// Clothes and hair that hang freely are simulated with few points. The mesh that is seen has many more, and each follows up to three
// of those: the game works out where it is, which way its surface faces, and packs that into the vertices for the graphics chip. It
// does so one number at a time, with up to four square roots and six divisions per point, each waiting for the one before. In Act 3
// that is three quarters of all work on cloth, and GameThread waits for it. Here it is done for four points at a time.
//
//   BG3_QUICK_CLOTH=1  this way. With BG3_AB=mesh:<seconds> in turns with the game's own.
//   BG3_QUICK_CLOTH=2  for the Mac: the game's own way, and the results of this one are compared with it.
//
// The result is the same but for rounding. Points out of the ordinary (no direction, directions that aren't at right angles) are
// done one by one the way the game does it, step by step.
//
// The first hook is where the game has cleared the memory for a piece's points and begins the first of its two loops; this does the work
// of both and goes on behind them. The second is at the end of a piece, for the time it took and for comparing.
#include "cloth_mesh.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <arm_neon.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, BEGIN = 0x7c8, GOES_ON = 0x7d8, DONE = 0x1780, END = 0x179c, NEXT = 0x17ac, LAST = 0x17c8 };
static const uint64_t MESH = 0x1424801f0;
static const uint32_t begin[7] = {0xf94015a0 /* ldr x0, [x13, #40] */, 0x52800081 /* mov w1, #4 */, 0x52800002 /* mov w2, #0 */, 0x6e2f1def /* eor v15 */,
                                  0xf9401403 /* ldr x3, [x0, #40] */, 0x8b0e0dc0 /* add x0, x14, x14, lsl #3 */, 0x1400003e /* b */};
static const uint32_t done[4] = {0xf9400487 /* ldr x7, [x4, #8] */, 0x58004537 /* ldr x23 */, 0xf81f8c97 /* str x23, [x4, #-8]! */, 0x94000251 /* bl */};
static const uint32_t end[5] = {0x910141ad /* add x13, x13, #0x50 */, 0xf9406497 /* ldr x23, [x4, #200] */, 0xeb1701bf /* cmp x13, x23 */,
                                0x54000100 /* b.eq LAST */, 0x17fffbb8 /* b, the next piece */};

typedef struct { float at[3], arm[3], weight[3]; } Point;       // follows three points: where it is from them, by itself and as they turn
typedef struct { uint8_t a[0x50]; const float *normal; uint8_t b[8]; const float *tangent; } Shape;
typedef struct {
    const struct { uint8_t a[8]; const uint16_t *of; } *follows; // three each; 0xffff: none
    const Point *point;
    uint8_t a[4];
    int32_t count;
    uint8_t *out;                                                 // 20 bytes each: where, and the turn in four 16-bit numbers
    uint8_t b[8];
    const struct { uint8_t a[0x28]; const Shape *shape; } *mesh;
    uint8_t c[0x20];
} Piece;
_Static_assert(sizeof(Point) == 36 && sizeof(Piece) == 0x50 && __builtin_offsetof(Shape, tangent) == 0x60 && __builtin_offsetof(Piece, count) == 0x14 &&
               __builtin_offsetof(Piece, out) == 0x18 && __builtin_offsetof(Piece, mesh) == 0x28, "");
enum { STRIDE = 20 };

// ---- one point, as the game does it
static float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void cross3(const float *a, const float *b, float *to) {
    to[0] = a[1] * b[2] - a[2] * b[1], to[1] = a[2] * b[0] - a[0] * b[2], to[2] = a[0] * b[1] - a[1] * b[0];
}
static void unit3(float *a) { // too short: nothing
    const float l = sqrtf(dot3(a, a)), by = l > 1e-7f ? 1 / l : 0;
    for (int k = 0; k < 3; k++) a[k] = l > 1e-7f ? a[k] * by : 0;
}
static void one(const float *normal, const float *tangent, int16_t *to) {
    float n[3] = {normal[0], normal[1], normal[2]}, b[3], t[3], c[3], q[4];
    unit3(n), cross3(tangent, n, b), unit3(b), cross3(n, b, t), unit3(t);
    const float nt = dot3(n, t), nb = dot3(n, b);
    if (fabsf(nt) > 1e-5f || fabsf(nb) > 1e-5f || fabsf(dot3(t, b)) > 1e-5f) { // not at right angles
        for (int k = 0; k < 3; k++) t[k] -= n[k] * nt;
        const float along = dot3(t, b) / dot3(t, t);
        for (int k = 0; k < 3; k++) b[k] = b[k] - n[k] * nb - t[k] * along;
        unit3(t), unit3(b);
    }
    cross3(b, n, c);
    const float hand = dot3(c, t);
    if (hand < 0) for (int k = 0; k < 3; k++) n[k] = -n[k];
    const float sum = t[0] + b[1] + n[2];
    if (sum > 0) {
        const float r = sqrtf(sum + 1), by = 0.5f / r;
        q[0] = (b[2] - n[1]) * by, q[1] = (n[0] - t[2]) * by, q[2] = (t[1] - b[0]) * by, q[3] = 0.25f / by;
    } else if (t[0] > b[1] && t[0] > n[2]) {
        const float r = sqrtf(t[0] + 1 - b[1] - n[2]), by = 0.5f / r;
        q[0] = 0.25f / by, q[1] = (b[0] + t[1]) * by, q[2] = (t[2] + n[0]) * by, q[3] = (b[2] - n[1]) * by;
    } else if (b[1] > n[2]) {
        const float r = sqrtf(b[1] + 1 - t[0] - n[2]), by = 0.5f / r;
        q[0] = (b[0] + t[1]) * by, q[1] = 0.25f / by, q[2] = (n[1] + b[2]) * by, q[3] = (n[0] - t[2]) * by;
    } else {
        const float r = sqrtf(n[2] + 1 - t[0] - b[1]), by = 0.5f / r;
        q[0] = (n[0] + t[2]) * by, q[1] = (n[1] + b[2]) * by, q[2] = 0.25f / by, q[3] = (t[1] - b[0]) * by;
    }
    const float by = 1 / sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int k = 0; k < 4; k++) q[k] *= by;
    if (!(fabsf(q[3]) <= 3.4e38f)) q[3] = signbit(q[3]) ? -0.f : 0.f;
    // The last number's sign tells the shader which hand it is, so it is never nothing.
    const int below = signbit(q[3]) != 0;
    if (fabsf(q[3]) < 1e-5f && (below || hand < 0)) q[3] = below ? -1e-5f : 1e-5f;
    if (below != (hand < 0)) for (int k = 0; k < 4; k++) q[k] = -q[k];
    for (int k = 0; k < 4; k++) {
        const float v = q[k] * 32767.f;
        const int whole = v >= -2e9f && v <= 2e9f ? (int)v : 0;
        to[k] = (int16_t)whole ? (int16_t)whole : (int16_t)(signbit(q[k]) ? -1 : q[k] != 0);
    }
}

// ---- four at a time
typedef float32x4_t F4;
typedef struct { F4 x, y, z; } V3;
static inline V3 cross(V3 a, V3 b) {
    return (V3){vfmsq_f32(vmulq_f32(a.y, b.z), a.z, b.y), vfmsq_f32(vmulq_f32(a.z, b.x), a.x, b.z), vfmsq_f32(vmulq_f32(a.x, b.y), a.y, b.x)};
}
static inline F4 dot(V3 a, V3 b) { return vfmaq_f32(vfmaq_f32(vmulq_f32(a.x, b.x), a.y, b.y), a.z, b.z); }
static inline F4 one_by_root(F4 a) { // to about 24 bits
    F4 r = vrsqrteq_f32(a);
    r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(a, r), r));
    return vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(a, r), r));
}
static inline V3 times(V3 a, F4 by) { return (V3){vmulq_f32(a.x, by), vmulq_f32(a.y, by), vmulq_f32(a.z, by)}; }
static inline V3 unit(V3 a, uint32x4_t *fine) { // fine: neither too short nor too long for the estimate
    const F4 l = dot(a, a);
    *fine = vandq_u32(*fine, vandq_u32(vcgtq_f32(l, vdupq_n_f32(1.1e-14f)), vcltq_f32(l, vdupq_n_f32(1e30f))));
    return times(a, one_by_root(l));
}
static inline F4 pick(uint32x4_t which, F4 a, F4 b) { return vbslq_f32(which, a, b); }
// The turn of each in to[i][0..3]. 0: one of them is out of the ordinary, and nothing is written.
static inline int four(V3 n, V3 tangent, int16x8_t to[2]) {
    uint32x4_t fine = vdupq_n_u32(~0u);
    n = unit(n, &fine);
    const V3 b = unit(cross(tangent, n), &fine), t = unit(cross(n, b), &fine);
    const F4 off = vmaxq_f32(vmaxq_f32(vabsq_f32(dot(n, t)), vabsq_f32(dot(n, b))), vabsq_f32(dot(t, b)));
    fine = vandq_u32(fine, vcltq_f32(off, vdupq_n_f32(0.9e-5f)));
    if (vminvq_u32(fine) == 0) return 0;
    // t is n x b, so b x n is against it: always the same hand, for which n is turned round.
    n = (V3){vnegq_f32(n.x), vnegq_f32(n.y), vnegq_f32(n.z)};
    // The game divides each case by its own root first; as all four numbers are brought to length one afterwards, that can be left out.
    const F4 a = vsubq_f32(b.z, n.y), c = vsubq_f32(n.x, t.z), d = vsubq_f32(t.y, b.x), e = vaddq_f32(b.x, t.y), f = vaddq_f32(t.z, n.x), g = vaddq_f32(n.y, b.z);
    const F4 unity = vdupq_n_f32(1), sum = vaddq_f32(vaddq_f32(t.x, b.y), n.z);
    const uint32x4_t w = vcgtq_f32(sum, vdupq_n_f32(0)), x = vandq_u32(vcgtq_f32(t.x, b.y), vcgtq_f32(t.x, n.z)), y = vcgtq_f32(b.y, n.z);
    const F4 lw = vaddq_f32(unity, sum), lx = vsubq_f32(vsubq_f32(vaddq_f32(unity, t.x), b.y), n.z);
    const F4 ly = vsubq_f32(vsubq_f32(vaddq_f32(unity, b.y), t.x), n.z), lz = vsubq_f32(vsubq_f32(vaddq_f32(unity, n.z), t.x), b.y);
    F4 q0 = pick(w, a, pick(x, lx, pick(y, e, f))), q1 = pick(w, c, pick(x, e, pick(y, ly, g)));
    F4 q2 = pick(w, d, pick(x, f, pick(y, g, lz))), q3 = pick(w, lw, pick(x, a, pick(y, c, d)));
    const F4 l = vfmaq_f32(vfmaq_f32(vfmaq_f32(vmulq_f32(q0, q0), q1, q1), q2, q2), q3, q3);
    // Its sign tells the hand: below nothing here, and never nothing itself.
    const uint32x4_t sign = vdupq_n_u32(0x80000000u), turn = vbicq_u32(sign, vreinterpretq_u32_f32(q3));
    const F4 by = vreinterpretq_f32_u32(veorq_u32(vreinterpretq_u32_f32(vmulq_f32(one_by_root(l), vdupq_n_f32(32767))), turn));
    q0 = vmulq_f32(q0, by), q1 = vmulq_f32(q1, by), q2 = vmulq_f32(q2, by), q3 = vminq_f32(vmulq_f32(q3, by), vdupq_n_f32(-0.32767f));
    // What would be rounded to nothing keeps its sign: -1, 0 or 1.
#define WHOLE(v)                                                                                                                   \
    ({ const int32x4_t i = vcvtq_s32_f32(v), s = vreinterpretq_s32_f32(v);                                                         \
       vbslq_s32(vceqzq_s32(i), vorrq_s32(vshrq_n_s32(s, 31), vreinterpretq_s32_u32(vshrq_n_u32(vtstq_s32(s, s), 31))), i); })
    const int16x8_t p = vcombine_s16(vmovn_s32(WHOLE(q0)), vmovn_s32(WHOLE(q1))), r = vcombine_s16(vmovn_s32(WHOLE(q2)), vmovn_s32(WHOLE(q3)));
    const int16x8_t pp = vzip1q_s16(p, vextq_s16(p, p, 4)), rr = vzip1q_s16(r, vextq_s16(r, r, 4)); // 0 1 0 1 ..., 2 3 2 3 ...
    to[0] = vreinterpretq_s16_s32(vzip1q_s32(vreinterpretq_s32_s16(pp), vreinterpretq_s32_s16(rr)));
    to[1] = vreinterpretq_s16_s32(vzip2q_s32(vreinterpretq_s32_s16(pp), vreinterpretq_s32_s16(rr)));
    return 1;
}
static inline F4 load3(const float *p) { return vcombine_f32(vld1_f32(p), vld1_lane_f32(p + 2, vdup_n_f32(0), 0)); } // not one byte more
static inline F4 yzx(F4 a) { return vcopyq_laneq_f32(vextq_f32(a, a, 1), 2, a, 0); }
static inline F4 cross_of(F4 a, F4 b) { return yzx(vfmsq_f32(vmulq_f32(a, yzx(b)), yzx(a), b)); }
static inline F4 turned(F4 v, F4 q) {
    const F4 half = cross_of(q, v), t = vaddq_f32(half, half);
    return vaddq_f32(vfmaq_laneq_f32(v, t, q, 3), cross_of(q, t));
}
static inline void store3(float *to, F4 v) { vst1_f32(to, vget_low_f32(v)), vst1q_lane_f32(to + 2, v, 2); }

// moved, turns: of the simulated points, 3 and 4 numbers each. at, normal: room for 3 numbers for each point.
void bg3_cloth_mesh(const Point *point, const uint16_t *of, int count, const float *moved, const float *turns, const float *normals,
                    const float *tangents, float *at, float *normal, uint8_t *out) {
    for (int i = 0; i < count; i++) {
        const Point *p = &point[i];
        const F4 own = load3(normals + 3 * i);
        F4 sum = load3(p->at), facing = vdupq_n_f32(0), turn = facing;
        for (int k = 0; k < 3; k++) {
            const uint32_t from = of[3 * i + k];
            if (from == 0xffff) continue;
            const F4 q = vld1q_f32(turns + 4 * from), weight = vld1q_dup_f32(&p->weight[k]);
            sum = vfmaq_f32(sum, load3(moved + 3 * from), weight);
            facing = vfmaq_f32(facing, turned(own, q), weight);
            turn = vfmaq_f32(turn, q, weight);
        }
        store3(at + 3 * i, vaddq_f32(sum, turned(load3(p->arm), turn)));
        store3(normal + 3 * i, facing);
    }
    for (int i = 0; i < count; i += 4) {
        const int n = count - i < 4 ? count - i : 4;
        float some[2][12];
        const float *from[2] = {normal + 3 * i, tangents + 3 * i};
        if (n < 4) { // the last ones: filled up with the first of them
            for (int k = 0; k < 24; k++) some[k / 12][k % 12] = from[k / 12][k % 12 < 3 * n ? k % 12 : k % 3];
            from[0] = some[0], from[1] = some[1];
        }
        const float32x4x3_t a = vld3q_f32(from[0]), b = vld3q_f32(from[1]);
        int16x8_t packed[2];
        int16_t turn[4][4];
        if (four((V3){a.val[0], a.val[1], a.val[2]}, (V3){b.val[0], b.val[1], b.val[2]}, packed)) vst1q_s16(turn[0], packed[0]), vst1q_s16(turn[2], packed[1]);
        else for (int k = 0; k < n; k++) one(normal + 3 * (i + k), tangents + 3 * (i + k), turn[k]);
        for (int k = 0; k < n; k++) { // may be memory that isn't cached: few and whole writes, and never read
            uint8_t *to = out + (size_t)STRIDE * (size_t)(i + k);
            int32_t half[2];
            memcpy(half, turn[k], 8);
            vst1q_s32((int32_t *)(void *)to, vsetq_lane_s32(half[0], vreinterpretq_s32_f32(load3(at + 3 * (i + k))), 3));
            memcpy(to + 16, &half[1], 4);
        }
    }
}

// ---- the hooks
uint64_t bg3_mesh_go_on, bg3_mesh_done, bg3_mesh_next, bg3_mesh_last;
static int g_how, g_off; // BG3_QUICK_CLOTH; just now the game's own way
static struct { uint64_t ns; uint32_t points, pieces; } g_took[2]; // [1]: the game's way
static struct { uint32_t points, far, turned; float most; int most_turn; } g_check;
typedef struct { uint64_t since; uint8_t *mine; uint32_t off; } Now;
static _Thread_local Now t_now;
extern char bg3_mesh_begin_hook[], bg3_mesh_end_hook[];

// 1: all is done.
__attribute__((used)) int bg3_mesh_begin(const Piece *p, const uint8_t *stack, float *at, float *normal) {
    t_now = (Now){.since = os_monotonic_ns(), .off = g_how == 2 || __atomic_load_n(&g_off, __ATOMIC_RELAXED)};
    const float *moved = *(const float *const *)(const void *)(stack + 0xb0), *turns = *(const float *const *)(const void *)(stack + 0xa0);
    const Shape *s = p->mesh->shape;
    if (g_how == 2) {
        const size_t n = (size_t)p->count;
        uint8_t *room = malloc(n * (STRIDE + 24));
        if (room) bg3_cloth_mesh(p->point, p->follows->of, p->count, moved, turns, s->normal, s->tangent, (float *)(void *)(room + n * STRIDE),
                                 (float *)(void *)(room + n * (STRIDE + 12)), room);
        t_now.mine = room;
    }
    if (t_now.off) return 0;
    bg3_cloth_mesh(p->point, p->follows->of, p->count, moved, turns, s->normal, s->tangent, at, normal, p->out);
    return 1;
}
static void compare(const Piece *p, const uint8_t *mine) {
    for (int i = 0; i < p->count; i++) {
        float a[3], b[3];
        int16_t q[4], r[4];
        memcpy(a, mine + STRIDE * i, 12), memcpy(b, p->out + STRIDE * i, 12);
        memcpy(q, mine + STRIDE * i + 12, 8), memcpy(r, p->out + STRIDE * i + 12, 8);
        float far = 0;
        int turn = 0;
        for (int k = 0; k < 3; k++) far = fabsf(a[k] - b[k]) <= far ? far : isnan(a[k] - b[k]) ? 1e30f : fabsf(a[k] - b[k]); // also what isn't a number
        for (int k = 0; k < 4; k++) turn = abs(q[k] - r[k]) > turn ? abs(q[k] - r[k]) : turn;
        g_check.points++, g_check.far += far > 1e-5f, g_check.turned += turn > 4;
        if (far > g_check.most) g_check.most = far;
        if (turn > g_check.most_turn) g_check.most_turn = turn;
        static int told;
        if ((far > 1e-5f || turn > 4) && told < 20 && told++ < 20)
            fprintf(stderr, "[mesh] point %d of %d: %.6f %.6f %.6f, turn %d %d %d %d; the game: %.6f %.6f %.6f, turn %d %d %d %d\n", i, p->count, (double)a[0], (double)a[1],
                    (double)a[2], q[0], q[1], q[2], q[3], (double)b[0], (double)b[1], (double)b[2], r[0], r[1], r[2], r[3]);
    }
}
__attribute__((used)) void bg3_mesh_end(const Piece *p) {
    const Now now = t_now;
    if (!now.since) return; // a piece without points doesn't come by the first hook
    t_now = (Now){0};
    if (now.mine) compare(p, now.mine), free(now.mine);
    __atomic_fetch_add(&g_took[now.off].ns, os_monotonic_ns() - now.since, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_took[now.off].points, (uint32_t)p->count, __ATOMIC_RELAXED), __atomic_fetch_add(&g_took[now.off].pieces, 1, __ATOMIC_RELAXED);
}

#ifdef __APPLE__
#define SYM(s) "_" s
#define GO(s) "adrp x16, _" s "@PAGE\n ldr x16, [x16, _" s "@PAGEOFF]\n br x16\n"
#else
#define SYM(s) s
#define GO(s) "adrp x16, " s "\n ldr x16, [x16, :lo12:" s "]\n br x16\n"
#endif
// The game's registers are in x0 to x15. In both places it has just called a function, so of the others none holds anything.
#define KEEP                                                                                                                       \
    "sub sp, sp, #144\n stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n"                  \
    "stp x8, x9, [sp, #64]\n stp x10, x11, [sp, #80]\n stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n str x30, [sp, #128]\n"
#define BRING_BACK                                                                                                                 \
    "ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n ldp x8, x9, [sp, #64]\n"             \
    "ldp x10, x11, [sp, #80]\n ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n ldr x30, [sp, #128]\n add sp, sp, #144\n"
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_mesh_begin_hook") "\n" SYM("bg3_mesh_begin_hook") ":\n"
        KEEP "mov x0, x13\n mov x1, x4\n mov x2, x15\n mov x3, x12\n bl " SYM("bg3_mesh_begin") "\n mov w17, w0\n" BRING_BACK
        "cbz w17, 1f\n" GO("bg3_mesh_done")
        "1: ldr x0, [x13, #40]\n mov w1, #4\n mov w2, #0\n movi v15.16b, #0\n" GO("bg3_mesh_go_on")
        ".p2align 4\n.globl " SYM("bg3_mesh_end_hook") "\n" SYM("bg3_mesh_end_hook") ":\n"
        KEEP "mov x0, x13\n bl " SYM("bg3_mesh_end") "\n" BRING_BACK
        "add x13, x13, #0x50\n ldr x23, [x4, #200]\n cmp x13, x23\n b.eq 1f\n" GO("bg3_mesh_next")
        "1: " GO("bg3_mesh_last"));

static void jump(uint8_t *from, const char *to) {
    const uint32_t code[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t at = (uint64_t)(uintptr_t)to;
    memcpy(from, code, 8), memcpy(from + 8, &at, 8);
}
int bg3_cloth_mesh_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_QUICK_CLOTH");
    const int how = e ? atoi(e) : 0;
    if (how != 1 && how != 2) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != MESH) i++;
    const uint64_t at = i < fns ? f[i].off : 0;
    if (i == fns || at + END + sizeof end > code_size || memcmp(code + at + BEGIN, begin, sizeof begin) || memcmp(code + at + DONE, done, sizeof done) ||
        memcmp(code + at + END, end, sizeof end)) {
        fprintf(stderr, "[mesh] the code for cloth isn't what was expected; it stays as it was\n");
        return 0;
    }
    bg3_mesh_go_on = runs_at + at + GOES_ON, bg3_mesh_done = runs_at + at + DONE, bg3_mesh_next = runs_at + at + NEXT, bg3_mesh_last = runs_at + at + LAST;
    jump(code + at + BEGIN, bg3_mesh_begin_hook), jump(code + at + END, bg3_mesh_end_hook);
    g_how = how;
    fprintf(stderr, "[mesh] the points of cloth %s\n", how == 2 ? "are worked out twice and compared" : "are worked out four at a time");
    return 1;
}
void bg3_cloth_mesh_frame(void) {
    static uint32_t frame, frames[2];
    if (!g_how) return;
    const int off = g_how == 2 || bg3_ab_off("mesh");
    __atomic_store_n(&g_off, off, __ATOMIC_RELAXED), frames[off]++;
    if (++frame % 300) return;
    for (int i = 0; i < 2; i++) {
        const uint64_t ns = __atomic_exchange_n(&g_took[i].ns, 0, __ATOMIC_RELAXED);
        const uint32_t points = __atomic_exchange_n(&g_took[i].points, 0, __ATOMIC_RELAXED), pieces = __atomic_exchange_n(&g_took[i].pieces, 0, __ATOMIC_RELAXED);
        if (points) fprintf(stderr, "[mesh] %u frames %s: per frame %.1f pieces with %.0f points, %.3f ms on all threads, %.0f ns per point\n", frames[i], i ? "the game's way" : "four at a time",
                            (double)pieces / frames[i], (double)points / frames[i], (double)ns / 1e6 / frames[i], (double)ns / points);
        frames[i] = 0;
    }
    if (g_how == 2) fprintf(stderr, "[mesh] compared %u points: %u more than 0.01 mm away (at most %g m), %u turned more than 4 steps (at most %d)\n", g_check.points, g_check.far, (double)g_check.most, g_check.turned, g_check.most_turn);
}
