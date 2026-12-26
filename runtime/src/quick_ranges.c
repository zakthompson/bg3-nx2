// What a view sees: once the boxes of a list have been tested against its planes (quick_boxes.c), the game goes over all of them twice
// more. Each thing has a distance from which on it is shown and one up to which it is, each with a box of its own to measure from, so
// that is fourteen arrays to read, four boxes at a time. It does so for all, also for those that are out already, and that is most.
//
//   BG3_QUICK_RANGES=1  leaves out sixteen at a time that are all out, does both distances for the others in one go, and asks for the memory
//                       of the next ones that aren't. With BG3_AB=ranges:<seconds> in turns with the game's own way. Logs every 300 frames.
//   BG3_QUICK_RANGES=2  does it both ways and logs how many boxes came out differently, which should be none.
//
// The result is the same to the bit: a word for each box, ~0 if it is out; the loops only ever add to that, and the arithmetic is the same.
// The two loops are there twice, in the function for a view's lists and in the one it calls for the large list.
#include "quick_ranges.h"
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
enum { HEADER = 64, PLACES = 2 };
static struct { uint64_t fn; uint32_t begin, end; uint64_t sum; } place[PLACES] = { // sum: of the instructions from the head of the first loop to the end of the second
    {0x1428ac670, 0xc94, 0xe64, 0x800d8f4ea4786617}, {0x1428ab530, 0x704, 0x8e0, 0xcf0ad74694092d40}};
typedef struct { uint64_t x[16], x30, none; float v[16][4]; } Regs;
typedef struct { const float *lo[3], *hi[3], *range; } Ranges;
typedef struct { Ranges from, upto; float32x4_t eye[3], scale; uint32_t *out, n; } Work;
uint64_t bg3_ranges_on[PLACES], bg3_ranges_end[PLACES];
extern char bg3_ranges_hook_0[], bg3_ranges_hook_1[];
static int g_way;
static uint32_t g_off;
static struct { uint64_t calls, groups, spared, ns, wrong; } g_did;
#define ADD(what, n) __atomic_fetch_add(&g_did.what, n, __ATOMIC_RELAXED)

static inline float32x4_t most(float32x4_t a, float32x4_t b) { return vbslq_f32(vcgtq_f32(a, b), a, b); } // maxps: the second, if one isn't a number
static inline float32x4_t away(const Work *w, const Ranges *r, uint32_t i) { // the square of how far the box is
    float32x4_t d[3];
    for (int k = 0; k < 3; k++) {
        d[k] = most(vsubq_f32(vld1q_f32(r->lo[k] + i), w->eye[k]), vsubq_f32(w->eye[k], vld1q_f32(r->hi[k] + i)));
        d[k] = most(d[k], vdupq_n_f32(0)), d[k] = vmulq_f32(d[k], d[k]);
    }
    return vaddq_f32(d[2], vaddq_f32(d[1], d[0]));
}
static inline uint32x4_t beyond(const Work *w, uint32_t i) {
    const uint32x4_t near = vcgtq_f32(vmulq_f32(vld1q_f32(w->from.range + i), w->scale), away(w, &w->from, i));
    return vorrq_u32(near, vcgeq_f32(away(w, &w->upto, i), vmulq_f32(vld1q_f32(w->upto.range + i), w->scale)));
}
static inline int all_out(const uint32_t *out) {
    const uint32x4x4_t is = vld1q_u32_x4(out);
    return vminvq_u32(vandq_u32(vandq_u32(is.val[0], is.val[1]), vandq_u32(is.val[2], is.val[3]))) == ~0u;
}
static void soon(const Ranges *r, uint32_t i) {
    for (int k = 0; k < 3; k++) __builtin_prefetch(r->lo[k] + i), __builtin_prefetch(r->hi[k] + i);
    __builtin_prefetch(r->range + i);
}
static void quick(const Work *w) {
    const uint32_t n = (w->n + 3) / 4 * 4; // the arrays have room for that
    uint32_t i = 0, spared = 0;
    for (; i + 16 <= n; i += 16) {
        if (i + 48 <= n && !all_out(w->out + i + 32)) soon(&w->from, i + 32), soon(&w->upto, i + 32);
        if (all_out(w->out + i)) { spared++; continue; }
        for (uint32_t q = i; q < i + 16; q += 4) vst1q_u32(w->out + q, vorrq_u32(vld1q_u32(w->out + q), beyond(w, q)));
    }
    for (; i < n; i += 4) vst1q_u32(w->out + i, vorrq_u32(vld1q_u32(w->out + i), beyond(w, i)));
    ADD(calls, 1), ADD(groups, n / 16), ADD(spared, spared);
}
static void plain(const Work *w, uint32_t *out) { // both loops as the game has them
    for (uint32_t i = 0; i < w->n; i += 4) vst1q_u32(out + i, vorrq_u32(vcgtq_f32(vmulq_f32(vld1q_f32(w->from.range + i), w->scale), away(w, &w->from, i)), vld1q_u32(out + i)));
    for (uint32_t i = 0; i < w->n; i += 4) vst1q_u32(out + i, vorrq_u32(vcgeq_f32(away(w, &w->upto, i), vmulq_f32(vld1q_f32(w->upto.range + i), w->scale)), vld1q_u32(out + i)));
}
__attribute__((used)) uint64_t bg3_ranges(const Regs *r, uint64_t which) { // whether it is done
    if (__atomic_load_n(&g_off, __ATOMIC_RELAXED)) return 0;
    const uint64_t since = os_monotonic_ns();
    const uint8_t *stack = (const uint8_t *)(uintptr_t)r->x[4];
    const float *on[2]; // of the second: what the game takes from its stack between the loops
    memcpy(&on[0], stack + (which ? 0xf0 : 0x40), 8), memcpy(&on[1], stack + (which ? 0xe0 : 0xd0), 8);
#define AT(i) (const float *)(uintptr_t)r->x[i]
    Work w = {.out = (uint32_t *)(uintptr_t)r->x[0], .n = (uint32_t)r->x[1], .scale = vdupq_n_f32(r->v[0][0])};
    w.from = which ? (Ranges){{AT(3), AT(6), AT(14)}, {AT(8), AT(5), AT(13)}, AT(15)} : (Ranges){{AT(5), AT(6), AT(15)}, {AT(14), AT(13), AT(3)}, AT(12)};
    w.upto = which ? (Ranges){{AT(7), AT(9), AT(10)}, {AT(11), on[0], on[1]}, AT(12)} : (Ranges){{AT(8), AT(9), AT(10)}, {AT(11), on[0], on[1]}, AT(7)};
    for (int k = 0; k < 3; k++) w.eye[k] = vdupq_n_f32(r->v[1 + k][0]);
    uint32_t *before = NULL;
    const size_t size = ((size_t)w.n + 3) / 4 * 16;
    if (g_way == 2 && (before = malloc(size))) memcpy(before, w.out, size), plain(&w, before);
    quick(&w);
    if (before) {
        uint32_t wrong = 0;
        for (size_t i = 0; i < size / 4; i++) wrong += before[i] != w.out[i];
        if (wrong) ADD(wrong, wrong);
        free(before);
    }
    ADD(ns, os_monotonic_ns() - since);
    return 1;
}

#ifdef __APPLE__
#define SYM(s) "_" s
#define LOAD(r, s, at) "adrp x16, _" s "@PAGE\n add x16, x16, _" s "@PAGEOFF\n ldr " r ", [x16, #" at "]\n"
#else
#define SYM(s) s
#define LOAD(r, s, at) "adrp x16, " s "\n add x16, x16, :lo12:" s "\n ldr " r ", [x16, #" at "]\n"
#endif
// The game's registers are x0 to x15 and v0 to v15; all are kept. x16, x17, x22, x23 and x27 are free here.
#define HOOK(k, first, after)                                                                                                      \
    ".p2align 4\n.globl " SYM("bg3_ranges_hook_" k) "\n" SYM("bg3_ranges_hook_" k) ":\n"                                           \
    "sub sp, sp, #400\n stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n"                \
    "stp x8, x9, [sp, #64]\n stp x10, x11, [sp, #80]\n stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n str x30, [sp, #128]\n" \
    "stp q0, q1, [sp, #144]\n stp q2, q3, [sp, #176]\n stp q4, q5, [sp, #208]\n stp q6, q7, [sp, #240]\n"                          \
    "stp q8, q9, [sp, #272]\n stp q10, q11, [sp, #304]\n stp q12, q13, [sp, #336]\n stp q14, q15, [sp, #368]\n"                    \
    "mov x0, sp\n mov x1, #" k "\n bl " SYM("bg3_ranges") "\n mov x17, x0\n"                                                       \
    "ldp q0, q1, [sp, #144]\n ldp q2, q3, [sp, #176]\n ldp q4, q5, [sp, #208]\n ldp q6, q7, [sp, #240]\n"                          \
    "ldp q8, q9, [sp, #272]\n ldp q10, q11, [sp, #304]\n ldp q12, q13, [sp, #336]\n ldp q14, q15, [sp, #368]\n"                    \
    "ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n"                                   \
    "ldp x8, x9, [sp, #64]\n ldp x10, x11, [sp, #80]\n ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n ldr x30, [sp, #128]\n" \
    "add sp, sp, #400\n cbz x17, 1f\n" after "add x2, x1, #3\n and x2, x2, #0xfffffffffffffffc\n"                                  \
    LOAD("x16", "bg3_ranges_end", "8*" k) "br x16\n"                                                                               \
    "1: " first LOAD("x16", "bg3_ranges_on", "8*" k) "br x16\n"
__asm__(".text\n"
        HOOK("0", "add x27, x5, x2, lsl #2\n ldr q7, [x27]\n add x27, x6, x2, lsl #2\n ldr q6, [x27]\n", "ldr x6, [x4, #8]\n ldr x3, [x4, #64]\n ldr x14, [x4, #208]\n")
        HOOK("1", "add x27, x3, x2, lsl #2\n ldr q8, [x27]\n add x27, x6, x2, lsl #2\n ldr q7, [x27]\n",
             "ldr x3, [x4, #240]\n ldr x15, [x4, #224]\n ldr x6, [x4, #80]\n ldr x8, [x4, #64]\n ldr w14, [x4, #176]\n"));

static uint64_t sum_of(const uint8_t *p, uint32_t size) {
    uint64_t sum = 0xcbf29ce484222325u;
    for (uint32_t i = 0; i < size; i++) sum = (sum ^ p[i]) * 0x100000001b3u;
    return sum;
}
int bg3_quick_ranges_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_QUICK_RANGES");
    const int way = e ? atoi(e) : 0;
    if (way < 1 || way > 2) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t at[PLACES];
    uint32_t found = 0;
    for (uint32_t i = 0; i < fns; i++)
        for (int k = 0; k < PLACES; k++) if (f[i].va == place[k].fn) at[k] = f[i].off, found |= 1u << k;
    int fits = found == (1u << PLACES) - 1;
    for (int k = 0; fits && k < PLACES; k++) fits = at[k] + place[k].end <= code_size && sum_of(code + at[k] + place[k].begin, place[k].end - place[k].begin) == place[k].sum;
    if (!fits) {
        fprintf(stderr, "[ranges] the game's code isn't what was expected; it looks at the distances its own way\n");
        return 0;
    }
    g_way = way;
    const char *to[PLACES] = {bg3_ranges_hook_0, bg3_ranges_hook_1};
    for (int k = 0; k < PLACES; k++) {
        const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
        const uint64_t hook = (uint64_t)(uintptr_t)to[k], begin = at[k] + place[k].begin;
        bg3_ranges_on[k] = runs_at + begin + 16, bg3_ranges_end[k] = runs_at + at[k] + place[k].end;
        memcpy(code + begin, jump, 8), memcpy(code + begin + 8, &hook, 8);
    }
    fprintf(stderr, "[ranges] looks at the distances of boxes only where some aren't out yet%s\n", way == 2 ? ", and compares" : "");
    return 1;
}
void bg3_quick_ranges_frame(void) {
    static uint32_t frame;
    if (!g_way) return;
    __atomic_store_n(&g_off, (uint32_t)bg3_ab_off("ranges"), __ATOMIC_RELAXED);
    if (++frame % 300) return;
#define TAKE(what) ((double)__atomic_exchange_n(&g_did.what, 0, __ATOMIC_RELAXED) / 300)
    const double calls = TAKE(calls), groups = TAKE(groups), spared = TAKE(spared), ms = TAKE(ns) / 1e6;
    fprintf(stderr, "[ranges] per frame: %.1f lists, %.0f groups of 16, %.0f of them all out already, %.3f ms", calls, groups, spared, ms);
    if (g_way == 2) fprintf(stderr, "; %llu boxes came out differently so far", (unsigned long long)__atomic_load_n(&g_did.wrong, __ATOMIC_RELAXED));
    fprintf(stderr, "\n");
}
