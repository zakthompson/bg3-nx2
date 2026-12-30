// ls::VisualStreamSystem decides which things of the level have their models loaded. In every frame it goes through all of them, cell by
// cell, with a sphere around each, and asks twice whether it is out: behind a plane, too far away, or too small to be seen from there.
//
//   FIRST   what wasn't loaded, or is out by the wider limits:     out = out | test
//   SECOND  and of that only what is out by the narrow limits too: out = out & test
//
// So the first test says nothing about what isn't loaded (84% in Act 3), and the second nothing about what is and stays so. And of what is
// tested one reason is enough. But the game does the whole test for all, four at a time, with a square root and a division for each. In Act 3 the two
// take two thirds of the system's time, 0.4 to 0.6 ms per frame (log 544), and GameThread does them itself or waits for them.
//
//   BG3_QUICK_SPHERES=1  sixteen at a time; leaves them alone if all are settled. Else first the distance and an estimate of the size, and only
//                        for what these leave open the planes, and then the size as the game does it. With BG3_AB=spheres:<seconds>
//                        in turns with the game's own way. Logs every 300 frames.
//   BG3_QUICK_SPHERES=2  does it both ways and logs how many came out differently, which should be none. Slower.
//
// The result is the same to the bit: each reason is worked out in the same steps, and what is left out couldn't change it.
#include "quick_spheres.h"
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
enum { HEADER = 64, CHANGES = 0x1c8, LEAVES = 0x1e8 };
static const uint64_t FIRST = 0x14754b540, SECOND = 0x14754b1c0;
static const uint32_t starts[16] = {0xcb0700c6 /* sub x6, x6, x7 */, 0xd342fcc6 /* lsr x6, x6, #2 */, 0x6a0600df /* tst w6, w6 */, 0x54000eed /* b.le LEAVES */,
    0xa9bf3c8e /* stp x14, x15, [x4, #-16]! */, 0xa9bf3083 /* stp x3, x12, [x4, #-16]! */, 0xf9402483 /* ldr x3, [x4, #0x48] */, 0x58000efb /* ldr x27, the place of 1.0 */,
    0xbd400362 /* ldr s2, [x27] */, 0xf9402c8b /* ldr x11, [x4, #0x58] */, 0xf9402881 /* ldr x1, [x4, #0x50] */, 0xf9403080 /* ldr x0, [x4, #0x60] */,
    0xf9401489 /* ldr x9, [x4, #0x28] */, 0xf9401c8a /* ldr x10, [x4, #0x38] */, 0x4e040400 /* dup v0.4s, v0.s[0] */, 0x2a0603e6 /* mov w6, w6 */};
static const uint32_t changes[2] = {0x4eb01c63 /* orr v3.16b, v3.16b, v16.16b */, 0x4e301c63 /* and */};
static const uint32_t leaves[3] = {0xf8408490 /* ldr x16, [x4], #8 */, 0x52800011 /* mov w17, #0 */, 0xd65f03c0 /* ret */};
static const uint64_t NEAR = 0x147d5f840, LEAST = 0x147d5f8a0; // the game's numbers for the size
extern uint64_t g_bg3_moved;

typedef struct {
    const float *at[3], *radius, *reach; // of each thing; reach: how far away it may be at the most
    const float *eye;                    // x x x x y y y y z z z z and four times the most for all
    const float *planes;                 // each x x x x y y y y z z z z d d d d
    int32_t n_planes;
    float scale, limit, more;            // more: added to every reach
    uint32_t *out;                       // a word for each, ~0 if it is out
    uint32_t n;                          // there is room up to the next four
    int second;
} Spheres;
typedef struct { uint32_t settled, planes, sized; } Did; // how many weren't looked at, for how many the planes were needed, and for how many the size as the game works it out

static inline uint32x4_t size_out(float32x4_t squared, float32x4_t radius, float32x4_t inverse, float32x4_t near, float32x4_t least, float32x4_t scale) {
    const float32x4_t away = vsqrtq_f32(squared);
    float32x4_t t = vmulq_f32(inverse, away), d = vsubq_f32(away, radius), u;
    t = vbslq_f32(vcltq_f32(t, near), t, near), d = vbslq_f32(vcgtq_f32(d, least), d, least); // minps and maxps: the second, if one isn't a number
    t = vmulq_f32(t, t), u = vmulq_f32(t, t), u = vmulq_f32(u, u), u = vmulq_f32(u, t), u = vmulq_f32(u, scale);
    return vcleq_f32(vdivq_f32(radius, d), u);
}
// Whether a thing is certainly too small, without a root and a division: with a distance that is a little too short, both sides of the
// comparison only get worse for "out", by far more than rounding could make up for. If it says no, or a number is odd, nothing is known.
static inline uint32x4_t surely_small(float32x4_t squared, float32x4_t radius, float32x4_t inverse, float32x4_t near, float32x4_t least, float32x4_t scale) {
    const float32x4_t away = vmulq_f32(vmulq_f32(squared, vrsqrteq_f32(squared)), vdupq_n_f32(0.995f)); // the estimate is right to 1 in 256
    const float32x4_t t = vminq_f32(vmulq_f32(inverse, away), near), d = vmaxq_f32(vsubq_f32(away, radius), least);
    const float32x4_t t2 = vmulq_f32(t, t), t4 = vmulq_f32(t2, t2), u = vmulq_f32(vmulq_f32(vmulq_f32(t4, t4), t2), scale); // t to the tenth
    const uint32x4_t usual = vandq_u32(vcgtq_f32(u, vdupq_n_f32(1e-25f)), vandq_u32(vcgezq_f32(radius), vcltq_f32(radius, vdupq_n_f32(1e25f))));
    return vandq_u32(usual, vcleq_f32(radius, vmulq_f32(vmulq_f32(d, u), vdupq_n_f32(0.999f))));
}
static Did test(const Spheres *s) {
    const float32x4_t near = vld1q_f32((const float *)(uintptr_t)(NEAR + g_bg3_moved)), least = vld1q_f32((const float *)(uintptr_t)(LEAST + g_bg3_moved));
    const float32x4_t inverse = vdupq_n_f32(1.0f / s->limit), scale = vdupq_n_f32(s->scale), more = vdupq_n_f32(s->more), most = vld1q_f32(s->eye + 12);
    const float32x4_t eye[3] = {vld1q_f32(s->eye), vld1q_f32(s->eye + 4), vld1q_f32(s->eye + 8)};
    const uint32x4_t turned = vdupq_n_u32(s->second ? 0 : ~0u); // what still counts: with the first test the bits that aren't set, with the second those that are
    const int estimates = s->scale > 0 && s->limit > 0 && vminvq_f32(least) > 1e-10f && vminvq_f32(near) > 0;
    Did did = {0, 0, 0};
    const uint32_t n = (s->n + 3) / 4 * 4;
    for (uint32_t i = 0; i < n; i += 16) {
        const int fours = n - i < 16 ? (int)(n - i) / 4 : 4;
        uint32x4_t open[4], any = vdupq_n_u32(0);
        for (int q = 0; q < fours; q++) open[q] = veorq_u32(vld1q_u32(s->out + i + 4 * q), turned), any = vorrq_u32(any, open[q]);
        if (!vmaxvq_u32(any)) {
            did.settled += (uint32_t)fours * 4;
            continue;
        }
        // The distance and the estimate for all sixteen; mostly that is all.
        uint32x4_t out[4], left = vdupq_n_u32(0);
        float32x4_t squared[4];
        for (int q = 0; q < fours; q++) {
            const uint32_t k = i + 4 * (uint32_t)q;
            const float32x4_t radius = vld1q_f32(s->radius + k);
            const float32x4_t dx = vsubq_f32(vld1q_f32(s->at[0] + k), eye[0]), dy = vsubq_f32(vld1q_f32(s->at[1] + k), eye[1]), dz = vsubq_f32(vld1q_f32(s->at[2] + k), eye[2]);
            squared[q] = vaddq_f32(vmulq_f32(dz, dz), vaddq_f32(vmulq_f32(dy, dy), vmulq_f32(dx, dx)));
            float32x4_t far = vaddq_f32(vld1q_f32(s->reach + k), more);
            far = vaddq_f32(vbslq_f32(vcltq_f32(far, most), far, most), radius);
            out[q] = vcleq_f32(vmulq_f32(far, far), squared[q]);
            if (estimates) out[q] = vorrq_u32(out[q], surely_small(squared[q], radius, inverse, near, least, scale));
            left = vorrq_u32(left, vbicq_u32(open[q], out[q]));
        }
        if (vmaxvq_u32(left))
            for (int q = 0; q < fours; q++) {
                if (!vmaxvq_u32(vbicq_u32(open[q], out[q]))) continue;
                const uint32_t k = i + 4 * (uint32_t)q;
                const float32x4_t radius = vld1q_f32(s->radius + k), x = vld1q_f32(s->at[0] + k), y = vld1q_f32(s->at[1] + k), z = vld1q_f32(s->at[2] + k), behind = vsubq_f32(vdupq_n_f32(0), radius);
                for (int32_t p = 0; p < s->n_planes; p++) {
                    const float *of = s->planes + 16 * p;
                    const float32x4_t zd = vaddq_f32(vmulq_f32(vld1q_f32(of + 8), z), vld1q_f32(of + 12)), yx = vaddq_f32(vmulq_f32(vld1q_f32(of + 4), y), vmulq_f32(vld1q_f32(of), x));
                    out[q] = vorrq_u32(out[q], vcleq_f32(vaddq_f32(zd, yx), behind));
                }
                did.planes += 4;
                if (!vmaxvq_u32(vbicq_u32(open[q], out[q]))) continue;
                out[q] = vorrq_u32(out[q], size_out(squared[q], radius, inverse, near, least, scale)), did.sized += 4;
            }
        for (int q = 0; q < fours; q++) {
            const uint32x4_t was = vld1q_u32(s->out + i + 4 * q);
            vst1q_u32(s->out + i + 4 * q, s->second ? vandq_u32(was, out[q]) : vorrq_u32(was, out[q]));
        }
    }
    return did;
}

// ---- In the game
uint64_t bg3_spheres_first_on, bg3_spheres_second_on;
static int g_way, g_off; // 0: not asked for; 1: quick; 2: both, and compares
typedef struct { uint64_t calls, spheres, ns, settled, planes, sized; } Count; // of the first test, and of the second
static struct { Count of[2]; uint64_t wrong; } g_did;
static __thread struct { uint64_t since; uint32_t *own, *out, n, room; int second; } g_now;
extern char bg3_spheres_first_hook[], bg3_spheres_second_hook[];
#define ADD(what, n) __atomic_fetch_add(&g_did.what, n, __ATOMIC_RELAXED)

typedef struct { uint64_t x[16]; float v0[4]; } Regs;
__attribute__((used)) uint64_t bg3_spheres_begin(const Regs *r, uint64_t second) { // whether the game has to do it itself
    const uint8_t *stack = (const uint8_t *)(uintptr_t)r->x[4];
    const int32_t n = (int32_t)((r->x[6] - r->x[7]) >> 2);
    if (n <= 0) return 0;
#define ON_STACK(type, at) (*(type const *)(const void *)(stack + (at)))
    const float *size = ON_STACK(const float *, 0x28);
    const uint64_t *planes = *ON_STACK(const uint64_t *const *, 0x40);
    Spheres s = {.at = {(const float *)(uintptr_t)r->x[7], (const float *)(uintptr_t)r->x[2], (const float *)(uintptr_t)r->x[8]}, .radius = ON_STACK(const float *, 0x08), .reach = ON_STACK(const float *, 0x18),
                 .eye = *ON_STACK(const float *const *, 0x38), .planes = (const float *)(uintptr_t)planes[0], .n_planes = (int32_t)((planes[1] - planes[0]) >> 6), .scale = size[0], .limit = size[1], .more = r->v0[0],
                 .out = *ON_STACK(uint32_t *const *, 0x30), .n = (uint32_t)n, .second = (int)second};
    ADD(of[second].calls, 1), ADD(of[second].spheres, s.n);
    const uint64_t since = os_monotonic_ns();
    g_now.since = since, g_now.second = s.second, g_now.n = 0;
    if (g_way == 1 && __atomic_load_n(&g_off, __ATOMIC_RELAXED)) return 1;
    if (g_way == 2) {
        const uint32_t room = (s.n + 3) / 4 * 4;
        if (g_now.room < room) free(g_now.own), g_now.own = malloc(room * 4), g_now.room = g_now.own ? room : 0;
        if (g_now.room < room) return 1;
        memcpy(g_now.own, s.out, room * 4), g_now.out = s.out, g_now.n = room, s.out = g_now.own;
    }
    const Did did = test(&s);
    ADD(of[second].settled, did.settled), ADD(of[second].planes, did.planes), ADD(of[second].sized, did.sized);
    if (g_way == 2) return 1;
    ADD(of[second].ns, os_monotonic_ns() - since);
    return 0;
}
__attribute__((used)) void bg3_spheres_end(void) { // the game has done it
    ADD(of[g_now.second].ns, os_monotonic_ns() - g_now.since);
    uint32_t wrong = 0;
    for (uint32_t i = 0; i < g_now.n; i++) wrong += g_now.own[i] != g_now.out[i];
    if (wrong && !ADD(wrong, wrong)) fprintf(stderr, "[spheres] %u of %u come out differently\n", wrong, g_now.n);
}

#ifdef __APPLE__
#define SYM(s) "_" s
#define LOAD(r, s) "adrp x16, _" s "@PAGE\n ldr " r ", [x16, _" s "@PAGEOFF]\n"
#else
#define SYM(s) s
#define LOAD(r, s) "adrp x16, " s "\n ldr " r ", [x16, :lo12:" s "]\n"
#endif
// The game's registers are in x0 to x15 and v0 to v15. It calls these two through pointers, so by the usual rules only: it doesn't
// count on x0, x1, x2, x6 to x11 and any v afterwards, but they are cheap to keep, except for v. x16, x17, x22 and x23 are the
// translator's own and free here. When a function returns, x16 is the address and w17 whether all went well.
#define KEEP(size) "stp x29, x30, [sp, #-" size "]!\n stp x0, x1, [sp, #16]\n stp x2, x3, [sp, #32]\n stp x4, x5, [sp, #48]\n stp x6, x7, [sp, #64]\n stp x8, x9, [sp, #80]\n stp x10, x11, [sp, #96]\n stp x12, x13, [sp, #112]\n stp x14, x15, [sp, #128]\n"
#define BRING_BACK(size) "ldp x0, x1, [sp, #16]\n ldp x2, x3, [sp, #32]\n ldp x4, x5, [sp, #48]\n ldp x6, x7, [sp, #64]\n ldp x8, x9, [sp, #80]\n ldp x10, x11, [sp, #96]\n ldp x12, x13, [sp, #112]\n ldp x14, x15, [sp, #128]\n ldp x29, x30, [sp], #" size "\n"
#define HOOK(name, on, second)                                                                                                     \
    ".p2align 4\n.globl " SYM(name) "\n" SYM(name) ":\n"                                                                           \
    KEEP("160") "str q0, [sp, #144]\n add x0, sp, #16\n mov x1, #" second "\n bl " SYM("bg3_spheres_begin") "\n mov x16, x0\n ldr q0, [sp, #144]\n" BRING_BACK("160") \
    "cbnz x16, 2f\n ldr x16, [x4], #8\n mov w17, #0\n ret\n"                                                                       \
    /* the game's own way, which comes back here for the time it took; there is something to do, so its first jump isn't taken */    \
    "2: stp x29, x30, [sp, #-16]!\n adr x30, 1f\n sub x6, x6, x7\n lsr x6, x6, #2\n tst w6, w6\n" LOAD("x16", on) "br x16\n"       \
    "1: stp x16, x17, [sp, #-16]!\n" KEEP("160") "bl " SYM("bg3_spheres_end") "\n" BRING_BACK("160") "ldp x16, x17, [sp], #16\n ldp x29, x30, [sp], #16\n ret\n"
__asm__(".text\n" HOOK("bg3_spheres_first_hook", "bg3_spheres_first_on", "0") HOOK("bg3_spheres_second_hook", "bg3_spheres_second_on", "1"));

static void jump(uint8_t *from, const char *to) {
    const uint32_t code[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t at = (uint64_t)(uintptr_t)to;
    memcpy(from, code, 8), memcpy(from + 8, &at, 8);
}
int bg3_quick_spheres_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_QUICK_SPHERES");
    const int way = e ? atoi(e) : 0;
    if (way < 1 || way > 2) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t at[2] = {0, 0};
    int found = 0;
    for (uint32_t i = 0; i < fns; i++)
        for (int k = 0; k < 2; k++)
            if (f[i].va == (k ? SECOND : FIRST)) at[k] = f[i].off, found |= 1 << k;
    for (int k = 0; k < 2; k++)
        if (found != 3 || at[k] + LEAVES + sizeof leaves > code_size || memcmp(code + at[k], starts, sizeof starts) || memcmp(code + at[k] + CHANGES, &changes[k], 4) ||
            memcmp(code + at[k] + LEAVES, leaves, sizeof leaves)) {
            fprintf(stderr, "[spheres] the game's code isn't what was expected; it looks for what to load its own way\n");
            return 0;
        }
    g_way = way;
    bg3_spheres_first_on = runs_at + at[0] + 16, bg3_spheres_second_on = runs_at + at[1] + 16;
    jump(code + at[0], bg3_spheres_first_hook), jump(code + at[1], bg3_spheres_second_hook);
    fprintf(stderr, way == 2 ? "[spheres] looks for what to load twice and compares\n" : "[spheres] looks for what to load without what is settled\n");
    return 1;
}
void bg3_quick_spheres_frame(void) {
    if (!g_way) return;
    static struct { Count of[2]; uint32_t frames; } side[2]; // [1]: the game's way
    static uint32_t frame;
    const int was = __atomic_load_n(&g_off, __ATOMIC_RELAXED);
    side[was].frames++;
    for (int k = 0; k < 2; k++) {
#define TAKE(what) side[was].of[k].what += __atomic_exchange_n(&g_did.of[k].what, 0, __ATOMIC_RELAXED)
        TAKE(calls), TAKE(spheres), TAKE(ns), TAKE(settled), TAKE(planes), TAKE(sized);
    }
    __atomic_store_n(&g_off, bg3_ab_off("spheres"), __ATOMIC_RELAXED);
    if (++frame % 300) return;
    for (int w = 0; w < 2; w++) {
        if (!side[w].frames) continue;
        const double per = side[w].frames;
        fprintf(stderr, "[spheres] %u frames%s", side[w].frames, w ? " the game's way" : "");
        for (int k = 0; k < 2; k++) {
            const Count *c = &side[w].of[k];
            fprintf(stderr, "; %s test: %.1f times, %.0f things, %.3f ms", k ? "second" : "first", (double)c->calls / per, (double)c->spheres / per, (double)c->ns / 1e6 / per);
            if (!w) fprintf(stderr, ", %.0f settled before, planes for %.0f, size of %.0f", (double)c->settled / per, (double)c->planes / per, (double)c->sized / per);
        }
        if (g_way == 2) fprintf(stderr, "; %llu came out differently so far", (unsigned long long)__atomic_load_n(&g_did.wrong, __ATOMIC_RELAXED));
        fprintf(stderr, "\n");
    }
    memset(side, 0, sizeof side);
}
