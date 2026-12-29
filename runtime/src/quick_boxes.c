// To find what a view sees, the game tests the boxes around all things of the level near it against the planes of the view, and then
// whether they are too small to be seen from there. It does so for four at a time, one plane after the other, and stops when all
// four are out. In Act 3 this is tens of thousands of boxes per frame, for the picture and for both of the sun's shadow maps, and
// everything that records draws waits for it. The processor guesses wrong again and again when four boxes will be out, and has to
// wait each time for numbers that come from memory: most of the time goes there, not into the arithmetic.
//
//   BG3_QUICK_BOXES=1  tests sixteen boxes at a time, beginning with the plane that left out the last ones, as neighbours are often
//                      out by the same; so there are fewer guesses and less arithmetic. With BG3_AB=boxes:<seconds> in turns
//                      with the game's own way. Logs what it did every 300 frames.
//   BG3_QUICK_BOXES=2  does it both ways and logs how many boxes came out differently, which should be none. Slower. Also logs what
//                      one box around each sixteen could decide, and how often the game changes its boxes.
//
// The result is the same to the bit. For a plane (n, d) the game works out max(lo.x n.x, hi.x n.x) + ... + d for a box from lo to hi,
// which is the corner furthest along n. As long as lo <= hi, the larger product is always that of hi if n.x >= 0, else that of
// lo, and rounding doesn't change that. So this takes the right corner to begin with. Odd boxes, for which lo <= hi
// isn't true (nor when it isn't a number), don't hold up the others of their sixteen. Some of the game's lists have
// many of them, all alike, where nothing is: so the first of a list is tested the game's way, once, and all that are the same to
// the bit get what came out for it. Different ones are tested the game's way with the three beside them. BG3_AB=odd:<seconds>
// tests all sixteen the game's way in turns if there is an odd one, and all boxes of a view with more than 16 planes. So are all
// boxes if a plane is infinite (none in Act 3) or if there are fewer than sixteen.
//
// Of sixteen that the first plane doesn't leave out, most other planes leave out none: for a plane with n.x >= 0 the corner of each has at least the
// smallest hi.x of all, else at most the largest lo.x, and so on. If even such a corner is in, all are, to the bit, as rounding keeps the
// order. That is worked out for four planes at once, and only those that are left are tested. BG3_AB=planes:<seconds> tests all in turns.
//
// The game has this as a function (BOXES) and once more in the middle of another (LISTS). Both have checks of ours at the start
// that do the work and go on behind it.
#include "quick_boxes.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <arm_neon.h>
#ifdef __clang__
#pragma STDC FP_CONTRACT OFF
#else
#pragma GCC optimize("fp-contract=off") // a product and a sum in one step would round differently
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, MOST_PLANES = 64 };
static const uint64_t BOXES = 0x1428b40d0; // (rdi: the arrays, rsi: a word for each box, ~0 if it is out, rdx, rcx: the planes)
static const uint64_t LISTS = 0x1428ac670; // what fills a view's lists
static const uint64_t FIRST = 0x1424e887f; // behind its call in the job that nearly everything in the drawing waits for
enum { IN_LISTS = 0x728, IN_LISTS_END = 0x15b8 };
static const uint32_t boxes_start[17] = {0xa9bf148f /* stp x15, x5, [x4, #-16]! */, 0xa9bf388d /* stp x13, x14, [x4, #-16]! */,
    0xa9bf3083 /* stp x3, x12, [x4, #-16]! */, 0xcb020021 /* sub x1, x1, x2 */, 0xf94000e0 /* ldr x0, [x7] */, 0xf94008e8, 0xf94010e9, 0xf94018ea,
    0xf94020eb, 0xf94028e3 /* ldr x3, [x7, #80] */, 0xd346fc21 /* lsr x1, x1, #6 */, 0x3941a096 /* ldrb w22, [x4, #104] */, 0x710002df,
    0x54000a01 /* b.ne */, 0xf94004ee /* ldr x14, [x7, #8] */, 0xcb0001ce, 0xd342fdce};
static const uint32_t boxes_end[6] = {0xa8c13083, 0xa8c1388d, 0xa8c1148f /* ldp x15, x5, [x4], #16 */, 0xf8408490 /* ldr x16, [x4], #8 */, 0x52800011 /* mov w17, #0 */, 0xd65f03c0};
enum { BOXES_END = 0x46c, BEFORE_LOOP = 0x6f8, STORES = 0x798 };
static const uint32_t before_loop[16] = {0xf940048e /* ldr x14, [x4, #8] */, 0xd2dfffef, 0xf2ffffef, 0xcb01016b, 0x6e231c63, 0x8a0f018c, 0xd342fd6b /* lsr x11, x11, #2 */,
    0xaa0c03ef, 0xb94031c3 /* ldr w3, [x14, #48] */, 0xaa0301ef, 0x6a0b017f, 0x5400b76d /* b.le */,
    0x4e826840 /* trn2 v0.4s, v2.4s, v2.4s */, 0x4e040442 /* dup v2.4s, v2.s[0] */, 0xfd4015c1 /* ldr d1, [x14, #40] */, 0xf9400c82 /* ldr x2, [x4, #24] */};
static const uint32_t stores[8] = {0xaa0203ef /* mov x15, x2 */, 0xf940208c /* ldr x12, [x4, #64] */, 0x8b0b081b, 0x3d800365 /* str q5, [x27] */, 0x9100116b,
    0xf9404097, 0xeb17017f, 0x54007022 /* b.hs */};
static const uint32_t lists_end[2] = {0xf940488e /* ldr x14, [x4, #144] */, 0x17fffd55 /* b */};

// The game's numbers for the size.
static const uint64_t NEAR = 0x147d5f840, LEAST = 0x147d5f8a0, HALF = 0x147d5f880;
extern uint64_t g_bg3_moved;

typedef struct {
    const float *lo[3], *hi[3];
    const float *planes; // each x x x x y y y y z z z z d d d d
    int64_t n_planes;
    uint32_t *out;
    uint32_t n;                 // boxes; there is room up to the next four
    uint32_t sized;             // whether what follows is set
    const int8_t *any_size;     // for each box: not 0 if it stays however small it is
    const float *radius;
    float eye[3], scale, reach; // of the view
} Boxes;

// ---- As the game does it
static uint32x4_t plain(const Boxes *b, uint32_t i) {
    uint32x4_t out = vdupq_n_u32(0);
    for (int64_t p = 0; p < b->n_planes; p++) {
        const float *n = b->planes + 16 * p;
        float32x4_t at[3];
        for (int k = 0; k < 3; k++) {
            const float32x4_t lo = vmulq_f32(vld1q_f32(b->lo[k] + i), vld1q_f32(n + 4 * k)), hi = vmulq_f32(vld1q_f32(b->hi[k] + i), vld1q_f32(n + 4 * k));
            at[k] = vbslq_f32(vcgtq_f32(lo, hi), lo, hi); // maxps: the second, if one isn't a number
        }
        out = vorrq_u32(out, vclezq_f32(vaddq_f32(vaddq_f32(at[2], vld1q_f32(n + 12)), vaddq_f32(at[1], at[0]))));
    }
    return out;
}
static uint32x4_t too_small(const Boxes *b, uint32_t i, float32x4_t near, float32x4_t least, float32x4_t half) {
    int32_t four;
    memcpy(&four, b->any_size + i, 4);
    const int8x16_t bytes = vreinterpretq_s8_s32(vsetq_lane_s32(four, vdupq_n_s32(0), 0));
    const uint32x4_t may = vreinterpretq_u32_s32(vmovl_s16(vget_low_s16(vmovl_s8(vget_low_s8(vaddq_s8(bytes, vdupq_n_s8(-1)))))));
    float32x4_t away[3];
    for (int k = 0; k < 3; k++) {
        const float32x4_t middle = vmulq_f32(vaddq_f32(vld1q_f32(b->lo[k] + i), vld1q_f32(b->hi[k] + i)), half), d = vsubq_f32(vdupq_n_f32(b->eye[k]), middle);
        away[k] = vmulq_f32(d, d);
    }
    const float32x4_t far = vsqrtq_f32(vaddq_f32(away[2], vaddq_f32(away[1], away[0]))), radius = vld1q_f32(b->radius + i);
    float32x4_t t = vmulq_f32(vdupq_n_f32(1.0f / b->reach), far), d = vsubq_f32(far, radius);
    t = vbslq_f32(vcltq_f32(t, near), t, near), t = vmulq_f32(t, t);
    d = vbslq_f32(vcgtq_f32(d, least), d, least);
    float32x4_t u = vmulq_f32(t, t);
    u = vmulq_f32(vmulq_f32(vmulq_f32(u, u), t), vdupq_n_f32(b->scale));
    return vandq_u32(vcleq_f32(vdivq_f32(radius, d), u), may);
}

// ---- The quick way
static int g_odd_off, g_planes_off;
static inline uint32x4_t beyond(float32x4_t x, float32x4_t y, float32x4_t z, float32x4_t d) { return vclezq_f32(vaddq_f32(vaddq_f32(z, d), vaddq_f32(y, x))); }
static uint32_t g_told, g_most; // the most planes a view had
static uint64_t g_why[4]; // boxes tested the game's way: few, a view's planes, odd ones; and those of views with more than 16 planes
static uint32x4_t first_odd(const Boxes *b, uint32_t i, uint32x4_t is[6]) { // finds it from i on, and what comes out for it
    while (b->lo[0][i] <= b->hi[0][i] && b->lo[1][i] <= b->hi[1][i] && b->lo[2][i] <= b->hi[2][i]) i++;
    float four[6][4];
    Boxes one = {.planes = b->planes, .n_planes = b->n_planes, .n = 4};
    for (int k = 0; k < 3; k++) {
        const float32x4_t lo = vld1q_dup_f32(b->lo[k] + i), hi = vld1q_dup_f32(b->hi[k] + i);
        is[k] = vreinterpretq_u32_f32(lo), is[3 + k] = vreinterpretq_u32_f32(hi);
        vst1q_f32(four[k], lo), vst1q_f32(four[3 + k], hi), one.lo[k] = four[k], one.hi[k] = four[3 + k];
    }
    if (__atomic_load_n(&g_told, __ATOMIC_RELAXED) < 8 && __atomic_fetch_add(&g_told, 1, __ATOMIC_RELAXED) < 8)
        fprintf(stderr, "[boxes] an odd one, number %u of %u: %g %g %g to %g %g %g\n", i, b->n, (double)four[0][0], (double)four[1][0], (double)four[2][0], (double)four[3][0], (double)four[4][0], (double)four[5][0]);
    return plain(&one, 0);
}
typedef struct { float32x4_t n[3], d; uint32x4_t below[3]; } Planes; // four of them; below: where n is negative
static void lay_out(Planes *to, const Boxes *b, int planes) {
    for (int p = 0; p < planes; p += 4) {
        float n[4][4];
        for (int m = 0; m < 4; m++) { // behind the last one comes that one again
            const float *of = b->planes + 16 * (p + m < planes ? p + m : planes - 1);
            for (int k = 0; k < 3; k++) n[k][m] = of[4 * k];
            n[3][m] = vminvq_f32(vld1q_f32(of + 12)); // not a number if one of them isn't
        }
        for (int k = 0; k < 3; k++) to[p / 4].n[k] = vld1q_f32(n[k]), to[p / 4].below[k] = vcltzq_f32(to[p / 4].n[k]);
        to[p / 4].d = vld1q_f32(n[3]);
    }
}
static uint64_t leave_out_none(const Planes *of, int planes, const Boxes *b, uint32_t i) { // a bit for each plane for which none of the sixteen from i on is out
    static const uint32_t bits[4] = {1, 2, 4, 8};
    const uint32x4_t bit = vld1q_u32(bits);
    float32x4_t lo[3], hi[3];
    for (int k = 0; k < 3; k++) {
        const float32x4x4_t l = vld1q_f32_x4(b->lo[k] + i), h = vld1q_f32_x4(b->hi[k] + i);
        lo[k] = vdupq_n_f32(vmaxvq_f32(vmaxq_f32(vmaxq_f32(l.val[0], l.val[1]), vmaxq_f32(l.val[2], l.val[3]))));
        hi[k] = vdupq_n_f32(vminvq_f32(vminq_f32(vminq_f32(h.val[0], h.val[1]), vminq_f32(h.val[2], h.val[3]))));
    }
    uint64_t none = 0;
    for (int p = 0; p < planes; p += 4, of++) {
        float32x4_t at[3];
        for (int k = 0; k < 3; k++) at[k] = vmulq_f32(vbslq_f32(of->below[k], lo[k], hi[k]), of->n[k]);
        none |= (uint64_t)vaddvq_u32(vandq_u32(vcgtzq_f32(vaddq_f32(vaddq_f32(at[2], of->d), vaddq_f32(at[1], at[0]))), bit)) << p;
    }
    return none;
}
static uint64_t test(const Boxes *b) { // how many were tested the game's way | how many weren't although there was an odd one among their four << 32
    typedef struct { const float *at[3]; float32x4_t n[3], d; } Plane;
    Plane plane[MOST_PLANES];
    Planes four[MOST_PLANES / 4];
    uint8_t order[MOST_PLANES]; // the one that left out the last sixteen comes first
    const int planes = b->n_planes < 0 ? 0 : (int)(b->n_planes > MOST_PLANES ? 0 : b->n_planes);
    uint32_t slow = b->n_planes > MOST_PLANES;
    uint64_t did = 0, few = 0;
    int known = 0;
    uint32x4_t like[6], for_it = vdupq_n_u32(0); // an odd one, and what comes out for it
    const int odd_off = __atomic_load_n(&g_odd_off, __ATOMIC_RELAXED);
    if (odd_off && b->n_planes > 16) slow = 1;
    for (int p = 0; p < planes; p++) {
        const float *n = b->planes + 16 * p;
        order[p] = (uint8_t)p;
        for (int k = 0; k < 3; k++) {
            plane[p].n[k] = vdupq_n_f32(n[4 * k]), plane[p].at[k] = n[4 * k] < 0 ? b->lo[k] : b->hi[k];
            const float32x4_t is = vld1q_f32(n + 4 * k);
            slow |= vminvq_u32(vandq_u32(vceqq_f32(plane[p].n[k], is), vcaltq_f32(is, vdupq_n_f32(__builtin_inff())))) == 0; // four times the same number
        }
        plane[p].d = vld1q_f32(n + 12);
    }
    const int skips = !slow && planes > 2 && b->n >= 16 && !__atomic_load_n(&g_planes_off, __ATOMIC_RELAXED);
    if (skips) lay_out(four, b, planes);
    const float32x4_t near = b->sized ? vld1q_f32((const float *)(NEAR + g_bg3_moved)) : vdupq_n_f32(0), least = b->sized ? vld1q_f32((const float *)(LEAST + g_bg3_moved)) : near;
    const float32x4_t half = b->sized ? vld1q_f32((const float *)(HALF + g_bg3_moved)) : near;
    const uint32_t n = (b->n + 3) / 4 * 4; // the arrays and what comes out have room for that
    for (uint32_t next = 0; next < n; next += 16) {
        const uint32_t i = next + 16 > n && n >= 16 ? n - 16 : next; // the last sixteen may have some that are done already
        uint32x4_t out[4] = {0};
        const int fours = n - i < 16 ? (int)(n - i) / 4 : 4;
        if (!slow && fours == 4) {
            uint32x4_t right[4] = {vdupq_n_u32(~0u), vdupq_n_u32(~0u), vdupq_n_u32(~0u), vdupq_n_u32(~0u)};
            for (int k = 0; k < 3; k++) {
                const float32x4x4_t lo = vld1q_f32_x4(b->lo[k] + i), hi = vld1q_f32_x4(b->hi[k] + i);
                __builtin_prefetch(b->lo[k] + i + 48), __builtin_prefetch(b->hi[k] + i + 48);
                for (int q = 0; q < 4; q++) right[q] = vandq_u32(right[q], vcleq_f32(lo.val[q], hi.val[q]));
            }
            const int odd = !vminvq_u32(vandq_u32(vandq_u32(right[0], right[1]), vandq_u32(right[2], right[3])));
            if (__builtin_expect(odd, 0)) {
                if (odd_off) goto again;
                if (!known) known = 1, for_it = first_odd(b, i, like);
                for (int q = 0; q < 4; q++) out[q] = vmvnq_u32(right[q]); // what comes out for these is replaced below
            }
            const int any = !odd || vmaxvq_u32(vorrq_u32(vorrq_u32(right[0], right[1]), vorrq_u32(right[2], right[3])));
            uint64_t none = 0;
            for (int j = 0; any && j < planes; j++) {
                const int p = order[j];
                if (none >> p & 1) continue;
                const float32x4_t *n = plane[p].n;
                const float32x4x4_t x = vld1q_f32_x4(plane[p].at[0] + i), y = vld1q_f32_x4(plane[p].at[1] + i), z = vld1q_f32_x4(plane[p].at[2] + i);
                for (int q = 0; q < 4; q++) out[q] = vorrq_u32(out[q], beyond(vmulq_f32(x.val[q], n[0]), vmulq_f32(y.val[q], n[1]), vmulq_f32(z.val[q], n[2]), plane[p].d));
                if (!vminvq_u32(vandq_u32(vandq_u32(out[0], out[1]), vandq_u32(out[2], out[3])))) {
                    if (!j && skips && !odd) none = leave_out_none(four, planes, b, i);
                    continue;
                }
                if (!odd) for (int q = 0; q < 4; q++) vst1q_u32(b->out + i + 4 * q, out[q]);
                for (int m = j; m; m--) order[m] = order[m - 1];
                order[0] = (uint8_t)p;
                if (!odd) goto out_of_it;
                break;
            }
            if (odd)
                for (int q = 0; q < 4; q++) {
                    if (vminvq_u32(right[q])) continue;
                    const uint32_t at = i + 4 * (uint32_t)q;
                    uint32x4_t same = vdupq_n_u32(~0u);
                    for (int k = 0; k < 3; k++) {
                        same = vandq_u32(same, vceqq_u32(vreinterpretq_u32_f32(vld1q_f32(b->lo[k] + at)), like[k]));
                        same = vandq_u32(same, vceqq_u32(vreinterpretq_u32_f32(vld1q_f32(b->hi[k] + at)), like[3 + k]));
                    }
                    if (vminvq_u32(vorrq_u32(right[q], same))) out[q] = vbslq_u32(right[q], out[q], for_it), did += 4ull << 32;
                    else out[q] = plain(b, at), did += 4;
                }
        } else
        again:
            for (int q = 0; q < fours; q++) out[q] = plain(b, i + 4 * (uint32_t)q), did += 4, few += fours < 4 ? 4 : 0;
        if (b->sized && !(vminvq_u32(vandq_u32(vandq_u32(out[0], out[1]), vandq_u32(out[2], out[3])))))
            for (int q = 0; q < fours; q++)
                if (!vminvq_u32(out[q])) out[q] = vorrq_u32(out[q], too_small(b, i + 4 * (uint32_t)q, near, least, half));
        for (int q = 0; q < fours; q++) vst1q_u32(b->out + i + 4 * q, out[q]);
    out_of_it:;
    }
    if (b->n_planes > (int64_t)__atomic_load_n(&g_most, __ATOMIC_RELAXED)) __atomic_store_n(&g_most, (uint32_t)b->n_planes, __ATOMIC_RELAXED);
    const uint64_t plainly = (uint32_t)did - few;
    if (few) __atomic_fetch_add(&g_why[0], few, __ATOMIC_RELAXED);
    if (plainly) __atomic_fetch_add(&g_why[slow ? 1 : 2], plainly, __ATOMIC_RELAXED);
    if (b->n_planes > 16) __atomic_fetch_add(&g_why[3], n, __ATOMIC_RELAXED);
    return did;
}

// ---- In the game
uint64_t bg3_boxes_on, bg3_boxes_in_lists_on, bg3_boxes_in_lists_end;
static int g_way, g_off; // 0: not asked for; 1: quick; 2: both, and compares
static struct { uint32_t calls, in_lists, plainly, spared, wrong; uint64_t boxes, boxes_in_lists, out, ns, ns_in_lists, ns_first; } g_did;
static __thread struct { uint32_t *out, room; Boxes b; } g_check;
extern char bg3_boxes_hook[], bg3_boxes_in_lists_hook[];
#define ADD(what, n) __atomic_fetch_add(&g_did.what, n, __ATOMIC_RELAXED)
static void did(uint64_t n) { ADD(plainly, (uint32_t)n), ADD(spared, (uint32_t)(n >> 32)); }

#ifdef __APPLE__
#define SYM(s) "_" s
#define LOAD(r, s) "adrp x16, _" s "@PAGE\n ldr " r ", [x16, _" s "@PAGEOFF]\n"
#else
#define SYM(s) s
#define LOAD(r, s) "adrp x16, " s "\n ldr " r ", [x16, :lo12:" s "]\n"
#endif
// The game's registers are in x0 to x15 and v0 to v15, of which a C function may change most; so all are kept. x16, x17, x22
// and x23 are the translator's own and free here. When a function returns, x16 is the address and w17 whether all went well.
#define KEEP                                                                                                                       \
    "sub sp, sp, #672\n"                                                                                                           \
    "stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n stp x8, x9, [sp, #64]\n"           \
    "stp x10, x11, [sp, #80]\n stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n str x30, [sp, #128]\n"                         \
    "stp q0, q1, [sp, #144]\n stp q2, q3, [sp, #176]\n stp q4, q5, [sp, #208]\n stp q6, q7, [sp, #240]\n"                          \
    "stp q8, q9, [sp, #272]\n stp q10, q11, [sp, #304]\n stp q12, q13, [sp, #336]\n stp q14, q15, [sp, #368]\n"                    \
    "stp q16, q17, [sp, #400]\n stp q18, q19, [sp, #432]\n stp q20, q21, [sp, #464]\n stp q22, q23, [sp, #496]\n"                  \
    "stp q24, q25, [sp, #528]\n stp q26, q27, [sp, #560]\n stp q28, q29, [sp, #592]\n stp q30, q31, [sp, #624]\n str x16, [sp, #656]\n str x17, [sp, #664]\n"
#define BRING_BACK                                                                                                                 \
    "ldp q0, q1, [sp, #144]\n ldp q2, q3, [sp, #176]\n ldp q4, q5, [sp, #208]\n ldp q6, q7, [sp, #240]\n"                          \
    "ldp q8, q9, [sp, #272]\n ldp q10, q11, [sp, #304]\n ldp q12, q13, [sp, #336]\n ldp q14, q15, [sp, #368]\n"                    \
    "ldp q16, q17, [sp, #400]\n ldp q18, q19, [sp, #432]\n ldp q20, q21, [sp, #464]\n ldp q22, q23, [sp, #496]\n"                  \
    "ldp q24, q25, [sp, #528]\n ldp q26, q27, [sp, #560]\n ldp q28, q29, [sp, #592]\n ldp q30, q31, [sp, #624]\n ldr x16, [sp, #656]\n ldr x17, [sp, #664]\n" \
    "ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n ldp x8, x9, [sp, #64]\n"           \
    "ldp x10, x11, [sp, #80]\n ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n ldr x30, [sp, #128]\n"                         \
    "add sp, sp, #672\n"
#define ENTRY(name) ".p2align 4\n.globl " SYM(name) "\n" SYM(name) ":\n"
__asm__(".text\n"
        // The whole function. If ours has done it, it returns as the game's does: to the address on the game's stack. Else the
        // game's runs and comes back to the second half, for the time it took.
        ENTRY("bg3_boxes_hook") "stp x29, x30, [sp, #-32]!\n"
        KEEP "mov x0, sp\n bl " SYM("bg3_boxes_begins") "\n str x0, [sp, #672+16]\n" BRING_BACK
        "ldr x16, [sp, #16]\n cbnz x16, 2f\n ldp x29, x30, [sp], #32\n ldr x16, [x4], #8\n mov w17, #0\n ret\n"
        "2: adr x30, 1f\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n sub x1, x1, x2\n"
        LOAD("x16", "bg3_boxes_on") "br x16\n"
        "1:\n" KEEP "ldr x0, [sp, #672+16]\n bl " SYM("bg3_boxes_ends") "\n" BRING_BACK "ldp x29, x30, [sp], #32\n ret\n"

        // In the middle of the other. If ours has done it, it goes on behind the loop.
        ENTRY("bg3_boxes_in_lists_hook")
        KEEP "mov x0, sp\n bl " SYM("bg3_boxes_in_lists") "\n str x0, [sp, #656]\n" BRING_BACK
        "cbz x16, 1f\n ldr x12, [x4, #0x40]\n" LOAD("x16", "bg3_boxes_in_lists_end") "br x16\n"
        "1: trn2 v0.4s, v2.4s, v2.4s\n dup v2.4s, v2.s[0]\n ldr d1, [x14, #0x28]\n ldr x2, [x4, #0x18]\n"
        LOAD("x16", "bg3_boxes_in_lists_on") "br x16\n");

static void check(const Boxes *b, const uint32_t *is) {
    uint32_t wrong = 0;
    for (uint32_t i = 0; i < b->n; i++) wrong += g_check.out[i] != is[i];
    if (wrong && !__atomic_load_n(&g_did.wrong, __ATOMIC_RELAXED)) fprintf(stderr, "[boxes] %u of %u boxes come out differently\n", wrong, b->n);
    ADD(wrong, wrong);
}
// Would one box around every sixteen (or 64) be of use? If it is out, so are all in it, to the bit, as rounding keeps the order; if its
// near corner is in for every plane, none of them is out by a plane.
static struct { uint64_t groups[2], out[2], by_box[2], in[2], arrays, again, changed, changed_boxes; } g_around;
static void around(const Boxes *b, const uint32_t *is) {
    for (int w = 0; w < 2; w++) {
        const uint32_t many = w ? 64 : 16;
        for (uint32_t i = 0; i + many <= b->n; i += many) {
            float lo[3], hi[3];
            int all = 1, any = 0;
            for (int k = 0; k < 3; k++) lo[k] = __builtin_inff(), hi[k] = -__builtin_inff();
            for (uint32_t m = i; m < i + many; m++) {
                if (!(b->lo[0][m] <= b->hi[0][m] && b->lo[1][m] <= b->hi[1][m] && b->lo[2][m] <= b->hi[2][m])) continue; // odd
                any = 1, all &= is[m] != 0;
                for (int k = 0; k < 3; k++) lo[k] = b->lo[k][m] < lo[k] ? b->lo[k][m] : lo[k], hi[k] = b->hi[k][m] > hi[k] ? b->hi[k][m] : hi[k];
            }
            if (!any) continue;
            int out = 0, in = 1;
            for (int64_t p = 0; p < b->n_planes; p++) {
                const float *n = b->planes + 16 * p;
                float far = n[12], near = n[12];
                for (int k = 0; k < 3; k++) far += n[4 * k] * (n[4 * k] < 0 ? lo[k] : hi[k]), near += n[4 * k] * (n[4 * k] < 0 ? hi[k] : lo[k]);
                out |= far <= 0, in &= near > 0;
            }
            __atomic_fetch_add(&g_around.groups[w], 1, __ATOMIC_RELAXED), __atomic_fetch_add(&g_around.out[w], (uint64_t)all, __ATOMIC_RELAXED);
            __atomic_fetch_add(&g_around.by_box[w], (uint64_t)out, __ATOMIC_RELAXED), __atomic_fetch_add(&g_around.in[w], (uint64_t)in, __ATOMIC_RELAXED);
        }
    }
    // The same boxes as the last time they were tested? Two threads at the same place may count one wrongly now and then.
    enum { PLACES = 4096 };
    static struct { const float *at; uint32_t n; uint64_t sum; } seen[PLACES];
    uint64_t sum = b->n;
    for (int k = 0; k < 3; k++)
        for (uint32_t i = 0; i < b->n; i++) {
            uint32_t v[2];
            memcpy(v, &b->lo[k][i], 4), memcpy(v + 1, &b->hi[k][i], 4);
            sum = (sum ^ v[0] ^ (uint64_t)v[1] << 32) * 0x9e3779b97f4a7c15u, sum ^= sum >> 29;
        }
    const uint32_t p = (uint32_t)(((uint64_t)(uintptr_t)b->lo[0] * 0x9e3779b97f4a7c15u) >> 52);
    __atomic_fetch_add(&g_around.arrays, 1, __ATOMIC_RELAXED);
    if (seen[p].at == b->lo[0]) {
        __atomic_fetch_add(&g_around.again, 1, __ATOMIC_RELAXED);
        if (seen[p].sum != sum) __atomic_fetch_add(&g_around.changed, 1, __ATOMIC_RELAXED), __atomic_fetch_add(&g_around.changed_boxes, b->n, __ATOMIC_RELAXED);
    }
    seen[p].at = b->lo[0], seen[p].n = b->n, seen[p].sum = sum;
}
static uint32_t *instead(uint32_t n) { // where the quick way writes when both are done
    if (g_check.room < n + 16) free(g_check.out), g_check.out = malloc((n + 16) * 4), g_check.room = g_check.out ? n + 16 : 0;
    return g_check.out;
}
typedef struct { uint64_t x[16], x30, none; float v[32][4]; } Regs;
static void outs(const Boxes *b) {
    uint32_t out = 0;
    for (uint32_t i = 0; i < b->n; i++) out += b->out[i] != 0;
    ADD(out, out);
}
__attribute__((used)) uint64_t bg3_boxes_begins(const Regs *r) { // 0: done; else when it began
    const uint64_t since = os_monotonic_ns();
    const uint64_t *of = (const uint64_t *)(uintptr_t)r->x[7];
    const uint8_t *stack = (const uint8_t *)(uintptr_t)r->x[4];
    Boxes b = {.planes = (const float *)(uintptr_t)r->x[2], .n_planes = (int32_t)((r->x[1] - r->x[2]) >> 6), .out = (uint32_t *)(uintptr_t)r->x[6], .sized = stack[0x38] != 0};
    const int32_t n = (int32_t)((of[1] - of[0]) >> 2);
    b.n = n < 0 ? 0 : (uint32_t)n;
    for (int k = 0; k < 3; k++) b.lo[k] = (const float *)(uintptr_t)of[2 * k], b.hi[k] = (const float *)(uintptr_t)of[6 + 2 * k];
    if (b.sized) {
        b.any_size = (const int8_t *)(uintptr_t)of[12];
        memcpy(b.eye, stack + 8, 12), memcpy(&b.radius, stack + 0x18, 8), memcpy(&b.scale, stack + 0x28, 4), memcpy(&b.reach, stack + 0x2c, 4);
    }
    ADD(calls, 1), ADD(boxes, b.n);
    if (g_way == 1 && __atomic_load_n(&g_off, __ATOMIC_RELAXED)) return since;
    if (g_way == 2) {
        g_check.b = b, b.out = instead(b.n);
        if (b.out) did(test(&b));
        else g_check.b.n = 0;
        return since;
    }
    did(test(&b));
    ADD(ns, os_monotonic_ns() - since);
    return 0;
}
__attribute__((used)) void bg3_boxes_ends(uint64_t since) {
    if (g_way == 2) check(&g_check.b, g_check.b.out), outs(&g_check.b), around(&g_check.b, g_check.b.out);
    else ADD(ns, os_monotonic_ns() - since);
}
__attribute__((used)) uint64_t bg3_boxes_in_lists(const Regs *r) { // whether it is done
    const uint8_t *stack = (const uint8_t *)(uintptr_t)r->x[4], *view = (const uint8_t *)(uintptr_t)r->x[14], *cell;
    memcpy(&cell, stack + 0x18, 8);
#define AT(i) (const float *)(uintptr_t)r->x[i]
    Boxes b = {.lo = {AT(1), AT(13), AT(6)}, .hi = {AT(7), AT(8), AT(9)}, .planes = (const float *)(const void *)(stack + 0x3b0), .n_planes = (int64_t)r->x[10],
               .out = (uint32_t *)(uintptr_t)r->x[0], .n = (uint32_t)r->x[11], .sized = 1, .scale = r->v[2][0], .reach = r->v[2][1]};
    memcpy(&b.any_size, cell + 0x2e0, 8), memcpy(&b.radius, cell + 0x1f0, 8), memcpy(b.eye, view + 0x28, 12);
    ADD(in_lists, 1), ADD(boxes_in_lists, b.n);
    if (g_way == 1 && __atomic_load_n(&g_off, __ATOMIC_RELAXED)) return 0;
    if (g_way == 1) {
        const uint64_t since = os_monotonic_ns();
        did(test(&b));
        const uint64_t took = os_monotonic_ns() - since;
        ADD(ns_in_lists, took);
        uint64_t back; // the return address of LISTS, above its 0x7f8 bytes and six registers
        memcpy(&back, (const uint8_t *)(uintptr_t)r->x[4] + 0x828, 8);
        if (back - g_bg3_moved == FIRST) ADD(ns_first, took);
        return 1;
    }
    uint32_t *own = b.out;
    if ((b.out = instead(b.n))) {
        did(test(&b)), b.out = own;
        const float32x4_t near = vld1q_f32((const float *)(NEAR + g_bg3_moved)), least = vld1q_f32((const float *)(LEAST + g_bg3_moved)), half = vld1q_f32((const float *)(HALF + g_bg3_moved));
        for (uint32_t i = 0; i < b.n; i += 4) vst1q_u32(own + i, vorrq_u32(plain(&b, i), too_small(&b, i, near, least, half)));
        check(&b, own), outs(&b), around(&b, own);
    }
    return 0; // the game does it again
}

static void jump(uint8_t *from, const char *to) {
    const uint32_t code[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t at = (uint64_t)(uintptr_t)to;
    memcpy(from, code, 8), memcpy(from + 8, &at, 8);
}
int bg3_quick_boxes_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_QUICK_BOXES");
    const int way = e ? atoi(e) : 0;
    if (way < 1 || way > 2) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t boxes = 0, lists = 0;
    int found = 0;
    for (uint32_t i = 0; i < fns; i++) {
        if (f[i].va == BOXES) boxes = f[i].off, found |= 1;
        if (f[i].va == LISTS) lists = f[i].off, found |= 2;
    }
#define IS(at, what) (!memcmp(code + (at), what, sizeof what))
    if (found != 3 || boxes + BOXES_END + sizeof boxes_end > code_size || lists + IN_LISTS_END + sizeof lists_end > code_size || !IS(boxes, boxes_start) ||
        !IS(boxes + BOXES_END, boxes_end) || !IS(lists + BEFORE_LOOP, before_loop) || !IS(lists + STORES, stores) || !IS(lists + IN_LISTS_END, lists_end)) {
        fprintf(stderr, "[boxes] the game's code isn't what was expected; it tests the boxes its own way\n");
        return 0;
    }
    g_way = way;
    bg3_boxes_on = runs_at + boxes + 16, bg3_boxes_in_lists_on = runs_at + lists + IN_LISTS + 16, bg3_boxes_in_lists_end = runs_at + lists + IN_LISTS_END;
    jump(code + boxes, bg3_boxes_hook), jump(code + lists + IN_LISTS, bg3_boxes_in_lists_hook);
    fprintf(stderr, way == 2 ? "[boxes] tests the boxes of the level twice and compares\n" : "[boxes] tests the boxes of the level sixteen at a time\n");
    return 1;
}
void bg3_quick_boxes_frame(void) {
    static uint32_t frame, off;
    if (!g_way) return;
    static struct { uint64_t ns, boxes; uint32_t frames; } side[2]; // [1]: with all planes tested
    static uint64_t before[2];
    const uint64_t ns = __atomic_load_n(&g_did.ns, __ATOMIC_RELAXED) + __atomic_load_n(&g_did.ns_in_lists, __ATOMIC_RELAXED), n = __atomic_load_n(&g_did.boxes, __ATOMIC_RELAXED) + __atomic_load_n(&g_did.boxes_in_lists, __ATOMIC_RELAXED);
    const int was = __atomic_load_n(&g_planes_off, __ATOMIC_RELAXED);
    side[was].ns += ns - before[0], side[was].boxes += n - before[1], side[was].frames++, before[0] = ns, before[1] = n;
    const int now = bg3_ab_off("boxes");
    __atomic_store_n(&g_off, now, __ATOMIC_RELAXED), __atomic_store_n(&g_odd_off, bg3_ab_off("odd"), __ATOMIC_RELAXED), __atomic_store_n(&g_planes_off, bg3_ab_off("planes"), __ATOMIC_RELAXED);
    off += (uint32_t)now;
    if (++frame % 300) return;
    if (side[1].frames && side[0].frames)
        fprintf(stderr, "[boxes] planes that leave out none skipped: %u frames, %.3f ms each, %.2f ns a box; all tested: %u frames, %.3f ms each, %.2f ns a box\n", side[0].frames, (double)side[0].ns / 1e6 / side[0].frames,
                (double)side[0].ns / (double)(side[0].boxes + 1), side[1].frames, (double)side[1].ns / 1e6 / side[1].frames, (double)side[1].ns / (double)(side[1].boxes + 1));
    memset(side, 0, sizeof side), before[0] = before[1] = 0;
#define TAKE(what) __atomic_exchange_n(&g_did.what, 0, __ATOMIC_RELAXED)
    const uint32_t calls = TAKE(calls), in_lists = TAKE(in_lists), plainly = TAKE(plainly), spared = TAKE(spared);
    const double boxes = TAKE(boxes) / 300.0, more = TAKE(boxes_in_lists) / 300.0, ms = TAKE(ns) / 300e6, ms_in_lists = TAKE(ns_in_lists) / 300e6, out = TAKE(out) / 300.0;
    fprintf(stderr, "[boxes] 300 frames, %u of them the game's way; per frame: %.1f times %.0f boxes in %.3f ms, and %.1f times %.0f boxes within the lists in %.3f ms (%.3f in the first job); %.0f the game's way, %.0f with odd ones all alike", off,
            calls / 300.0, boxes, ms, in_lists / 300.0, more, ms_in_lists, TAKE(ns_first) / 300e6, plainly / 300.0, spared / 300.0);
    if (g_way == 2) fprintf(stderr, "; %.0f out; %u came out differently", out, __atomic_load_n(&g_did.wrong, __ATOMIC_RELAXED));
    fprintf(stderr, "\n"), off = 0;
    double why[4];
    for (int i = 0; i < 4; i++) why[i] = (double)__atomic_exchange_n(&g_why[i], 0, __ATOMIC_RELAXED) / 300.0;
    fprintf(stderr, "[boxes] the game's way: %.0f as there were few, %.0f for the planes, %.0f odd ones; %.0f boxes for views with more than 16 planes, at most %u\n", why[0], why[1], why[2], why[3], __atomic_load_n(&g_most, __ATOMIC_RELAXED));
    if (g_way != 2) return;
#define EACH(what) (double)__atomic_exchange_n(&g_around.what, 0, __ATOMIC_RELAXED) / 300.0
    for (int w = 0; w < 2; w++) {
        const double groups = EACH(groups[w]), all_out = EACH(out[w]), by_box = EACH(by_box[w]), in = EACH(in[w]);
        fprintf(stderr, "[boxes] of %.0f groups of %d, %.0f are out, %.0f of them by one box around it; %.0f are within all planes by it\n", groups, w ? 64 : 16, all_out, by_box, in);
    }
    const double arrays = EACH(arrays), again = EACH(again), changed = EACH(changed), changed_boxes = EACH(changed_boxes);
    fprintf(stderr, "[boxes] %.1f arrays, %.1f seen before, of those %.2f with changes, %.0f boxes in them\n", arrays, again, changed, changed_boxes);
}
