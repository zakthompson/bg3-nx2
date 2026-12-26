// The game asks of thousands of things per frame whether they are hidden behind others: it has a small picture of what is far away where, in
// tiles of 32x4 pixels, and goes over all tiles of a rectangle to see whether the thing is nearer than what is there in any of them. (The game uses
// Intel's Masked Occlusion Culling for this; its messages say so. This is written from what the game's code does.)
//
//   BG3_QUICK_HIDDEN=1  does that here, with fewer instructions for each tile. The answer is the same. With BG3_AB=hidden:<seconds> in turns with
//                       the game's own way.
//   BG3_QUICK_HIDDEN=2  asks both and logs every 300 frames how often they answered differently, which should be never.
//
// A tile is four parts next to each other, 8 pixels wide each: two distances for each part (+0, +0x10), and which pixels have the second (+0x20).
// The thing at +0xf0 what a place on the screen is multiplied by, +0x100 what is added, +0x110 the last pixels, +0x12c and +0x130 how many tiles
// across and down, +0x140 the tiles.
#include "quick_hidden.h"
#include "vk_ab.h"
#include <arm_neon.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, SEEN = 0, HIDDEN = 1, OUTSIDE = 3, THE_GAMES = -1, LENGTH = 0x334 };
static const uint64_t FN = 0x14758b390;
static uint64_t g_sum = 0xa3c0abd3be7e5465; // of the function's instructions
uint64_t bg3_hidden_on;
uint32_t bg3_hidden_way; // as in the setting; 0 while the game's own way is on
static int g_way;
static struct { uint64_t asked, hidden, wrong; } g_did;
extern char bg3_hidden_hook[];

static inline uint32x4_t nearer(const uint8_t *tile, float32x4_t z) { // in which parts the thing is nearer than what is there, or as near
    const float32x4_t one = vld1q_f32((const float *)(const void *)tile), two = vld1q_f32((const float *)(const void *)(tile + 16));
    const uint32x4_t is = vld1q_u32((const uint32_t *)(const void *)(tile + 32));
    const float32x4_t a = vbslq_f32(vceqq_u32(is, vdupq_n_u32(~0u)), two, one), b = vbslq_f32(vceqzq_u32(is), one, two);
    return vcleq_f32(vbslq_f32(vcltq_f32(a, b), a, b), z); // minps: the second, if one isn't a number
}
__attribute__((used)) int bg3_hidden(const uint8_t *me, float x0, float y1, float x1, float y0, float w) { // in the order of the registers
    static const int32_t parts[4] = {0, 8, 16, 24};
    const uint8_t *tiles;
    int32_t across, down;
    memcpy(&tiles, me + 0x140, 8), memcpy(&across, me + 0x12c, 4), memcpy(&down, me + 0x130, 4);
    if (!tiles) return THE_GAMES;
    const float at_[4] = {x0, x1, y0, y1};
    const float32x4_t at = vaddq_f32(vmulq_f32(vld1q_f32(at_), vld1q_f32((const float *)(const void *)(me + 0xf0))), vld1q_f32((const float *)(const void *)(me + 0x100)));
    int32x4_t px = vbslq_s32(vcaltq_f32(at, vdupq_n_f32(2147483648.f)), vcvtq_s32_f32(at), vdupq_n_s32(INT32_MIN)); // cvttps2dq: what doesn't fit is the smallest number
    px = vmaxq_s32(vminq_s32(px, vld1q_s32((const int32_t *)(const void *)(me + 0x110))), vdupq_n_s32(0));
    const int32_t left = vgetq_lane_s32(px, 0), right = vgetq_lane_s32(px, 1), top = vgetq_lane_s32(px, 2), bottom = vgetq_lane_s32(px, 3);
    const int32_t t0 = left >> 5, t1 = (int32_t)((uint32_t)right + 32) >> 5, r0 = top >> 2, r1 = (int32_t)((uint32_t)bottom + 4) >> 2;
    if (t0 == t1 || r0 == r1) return OUTSIDE;
    const int32_t last = t1 - 1 > t0 ? t1 - 1 : t0, last_row = r1 - 1 > r0 ? r1 - 1 : r0; // the game looks at one at least
    if (last_row >= down || last >= across || t1 < 0 || r1 < 0) return THE_GAMES; // it has a message for that
    if (r1 < r0) return HIDDEN; // upside down: no row is within
    const float32x4_t z = vdupq_n_f32(1.0f / w);
    const int32x4_t from = vdupq_n_s32(left & ~7), upto = vdupq_n_s32((right + 8) & ~7), part = vld1q_s32(parts);
    const int32x4_t first = vaddq_s32(vdupq_n_s32(t0 * 32), part), end = vaddq_s32(vdupq_n_s32(last * 32), part);
    const uint32x4_t in_first = vandq_u32(vcgeq_s32(first, from), vcltq_s32(first, upto)), in_end = vandq_u32(vcgeq_s32(end, from), vcltq_s32(end, upto));
    const size_t row = (size_t)across * 48;
    const uint8_t *p = tiles + (size_t)r0 * row + (size_t)t0 * 48;
    for (int32_t r = r0; r <= last_row; r++, p += row) {
        const uint8_t *t = p, *e = p + (size_t)(last - t0) * 48;
        __builtin_prefetch(p + row), __builtin_prefetch(p + row + 64);
        uint32x4_t any = vandq_u32(nearer(t, z), in_first);
        if (t < e) any = vorrq_u32(any, vandq_u32(nearer(e, z), in_end));
        for (t += 48; t + 96 < e; t += 144) {
            if (vmaxvq_u32(any)) return SEEN;
            __builtin_prefetch(t + row), __builtin_prefetch(t + row + 64);
            any = vorrq_u32(vorrq_u32(nearer(t, z), nearer(t + 48, z)), nearer(t + 96, z));
        }
        for (; t < e; t += 48) any = vorrq_u32(any, nearer(t, z));
        if (vmaxvq_u32(any)) return SEEN;
    }
    return HIDDEN;
}
__attribute__((used)) void bg3_hidden_same(int ours, int games) {
    __atomic_fetch_add(&g_did.asked, 1, __ATOMIC_RELAXED), __atomic_fetch_add(&g_did.hidden, games != SEEN, __ATOMIC_RELAXED);
    if (ours != THE_GAMES && ours != games) __atomic_fetch_add(&g_did.wrong, 1, __ATOMIC_RELAXED);
}

#ifdef __APPLE__
#define SYM(s) "_" s
#define AT(r, s) "adrp " r ", _" s "@PAGE\n add " r ", " r ", _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define AT(r, s) "adrp " r ", " s "\n add " r ", " r ", :lo12:" s "\n"
#endif
// By the rules the game is built by, its caller keeps nothing in registers but what is in x3, x4, x5 and x12 to x15 here. A function returns with the
// address from the game's stack in x16 and 0 in w17.
#define KEEP "sub sp, sp, #112\n stp x3, x4, [sp]\n stp x5, x12, [sp, #16]\n stp x13, x14, [sp, #32]\n stp x15, x30, [sp, #48]\n str x7, [sp, #64]\n stp s0, s1, [sp, #72]\n stp s2, s3, [sp, #80]\n str s4, [sp, #88]\n"
#define BRING_BACK "ldp x3, x4, [sp]\n ldp x5, x12, [sp, #16]\n ldp x13, x14, [sp, #32]\n ldp x15, x30, [sp, #48]\n"
#define BEGIN "stp x29, x30, [sp, #-16]!\n stp x14, x5, [x4, #-16]!\n str x3, [x4, #-8]!\n sub x4, x4, #0x50\n" AT("x16", "bg3_hidden_on") "ldr x16, [x16]\n br x16\n"
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_hidden_hook") "\n" SYM("bg3_hidden_hook") ":\n" AT("x16", "bg3_hidden_way") "ldr w16, [x16]\n cbz w16, 1f\n"
        KEEP "str x16, [sp, #96]\n mov x0, x7\n bl " SYM("bg3_hidden") "\n" BRING_BACK "ldr x16, [sp, #96]\n cmp w16, #2\n b.eq 2f\n cmn w0, #1\n b.eq 3f\n"
        "add sp, sp, #112\n ldr x16, [x4], #8\n mov w17, #0\n ret\n"
        "3: ldr x7, [sp, #64]\n ldp s0, s1, [sp, #72]\n ldp s2, s3, [sp, #80]\n ldr s4, [sp, #88]\n add sp, sp, #112\n"
        "1: " BEGIN
        // Both: the game's comes back here, with its answer in x0 and the way back in x16 and w17
        "2: str w0, [sp, #92]\n ldr x7, [sp, #64]\n ldp s0, s1, [sp, #72]\n ldp s2, s3, [sp, #80]\n ldr s4, [sp, #88]\n adr x30, 4f\n" BEGIN
        "4: stp x3, x4, [sp]\n stp x5, x12, [sp, #16]\n stp x13, x14, [sp, #32]\n str x15, [sp, #48]\n stp x0, x16, [sp, #72]\n str x17, [sp, #96]\n"
        "mov w1, w0\n ldr w0, [sp, #92]\n bl " SYM("bg3_hidden_same") "\n" BRING_BACK "ldp x0, x16, [sp, #72]\n ldr x17, [sp, #96]\n add sp, sp, #112\n ret\n");

static uint64_t sum_of(const uint8_t *p, uint32_t size) {
    uint64_t sum = 0xcbf29ce484222325u;
    for (uint32_t i = 0; i < size; i++) sum = (sum ^ p[i]) * 0x100000001b3u;
    return sum;
}
int bg3_quick_hidden_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_QUICK_HIDDEN");
    const int way = e ? atoi(e) : 0;
    if (way < 1 || way > 2) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t at = 0;
    int found = 0;
    for (uint32_t i = 0; i < fns; i++) if (f[i].va == FN) at = f[i].off, found = 1;
    if (!found || at + LENGTH > code_size || sum_of(code + at, LENGTH) != g_sum) {
        fprintf(stderr, "[hidden] the game's code isn't what was expected; it looks for what is hidden its own way\n");
        return 0;
    }
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t to = (uint64_t)(uintptr_t)bg3_hidden_hook;
    bg3_hidden_on = runs_at + at + 16, bg3_hidden_way = (uint32_t)way, g_way = way;
    memcpy(code + at, jump, 8), memcpy(code + at + 8, &to, 8);
    fprintf(stderr, "[hidden] looks here for what is hidden behind other things%s\n", way == 2 ? ", and compares" : "");
    return 1;
}
void bg3_quick_hidden_frame(void) {
    static uint32_t frame;
    if (!g_way) return;
    __atomic_store_n(&bg3_hidden_way, bg3_ab_off("hidden") ? 0 : (uint32_t)g_way, __ATOMIC_RELAXED);
    if (g_way != 2 || ++frame % 300) return;
    const double asked = (double)__atomic_exchange_n(&g_did.asked, 0, __ATOMIC_RELAXED) / 300, hidden = (double)__atomic_exchange_n(&g_did.hidden, 0, __ATOMIC_RELAXED) / 300;
    fprintf(stderr, "[hidden] asked %.0f times per frame, %.0f of them hidden or outside; %llu different answers so far\n", asked, hidden, (unsigned long long)__atomic_load_n(&g_did.wrong, __ATOMIC_RELAXED));
}
