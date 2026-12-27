// The physics of what is seen (bodies with joints, things that fall) is stepped by a job that the update adds and that runs beside the drawing;
// GameThread waits for it at the start of the next frame. The job divides the time that has passed into steps of 1/60 s, at most three, and
// works through the whole physics for each: twice per frame at 30 frames per second, and three times after a frame that took 50 ms. So a slow
// frame makes the next one slower. In the end battle the job is through only 20 to 26 ms after the signal in frames over 35 ms (log 255).
//
//   BG3_PHYSICS_STEP=<n>  one step may be n/60 s long: 2 makes one step of two, and two (of 1/40 s) of three; 3 always makes one.
//                         With BG3_AB=physics:<seconds> in turns with the game's own way
//
// The time that passes in the physics stays the same, and what moves by itself (the figures' bodies) is still moved by as much as in the game: the
// job sets how much of the way a step makes from the same number. At 60 frames per second nothing changes, there is one step per frame anyway.
// Longer steps make joints softer and may let something thin and fast pass through another. The game's rules shouldn't be touched: while playing
// there is exactly one such job per drawn frame (logs 261 and 262), so its server, which has its own pace, doesn't run this physics.
//
// In the end battle on the console at 30 fps: 2.2 ms less per picture, late pictures 4.7 instead of 15.5% and, with the sides swapped, 11.1
// instead of 23.6% (logs 261 and 262).
//
// The number of steps is written to the stack by the job, and the length comes from a constant in two places. The hook writes both to the stack; the
// eight bytes at rsp+0x1a0 are free in this function. So jobs of two worlds at once don't meet.
#include "physics_step.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, COUNT_AT = 0x1f4, PLACES = 3 };
static const uint64_t STEPS = 0x14248fd80; // (rdi: the job; [rsp+0x30]: the time that has passed, ebx: how many steps fit into it, [rsp+0x2c]: how many it makes)
static const struct { uint32_t at, is[4]; } place[PLACES] = {
    {COUNT_AT, {0x71000c7f /* cmp w3, #3 */, 0x1a80b060 /* csel w0, w3, w0, lt */, 0xb9002c80 /* str w0, [x4, #44] */, 0xaa0703fc /* mov x28, x7 */}},
    {0x260, {0x58014c5b /* ldr x27, the constant's address */, 0xbd400360 /* ldr s0, [x27] */, 0xf9400c8f /* ldr x15, [x4, #24] */, 0x91007180 /* add x0, x12, #28 */}},
    {0x348, {0x5801451b /* ldr x27, the constant's address */, 0xbd400360 /* ldr s0, [x27] */, 0x52800006 /* mov w6, #0 */, 0x52800002 /* mov w2, #0 */}}};
static const uint32_t length[2] = {0xbd41a080 /* ldr s0, [x4, #0x1a0] */, 0xd503201f /* nop */};
uint64_t bg3_physics_go_on;
uint32_t bg3_physics_most = 1, bg3_physics_jobs, bg3_physics_wanted, bg3_physics_made; // sixtieths in one step just now; jobs, and steps in the game's way and in this
static uint32_t g_most;
extern char bg3_physics_step_hook[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define AT(s) "adrp x16, _" s "@PAGE\n add x16, x16, _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define AT(s) "adrp x16, " s "\n add x16, x16, :lo12:" s "\n"
#endif
// x16, x17, x22, x23 and v16 and up are the translator's own and free here.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_physics_step_hook") "\n" SYM("bg3_physics_step_hook") ":\n"
        "cmp w3, #3\n csel w0, w3, w0, lt\n"                              // how many the game makes
        "mov w22, w0\n movz w23, #0x8889\n movk w23, #0x3c88, lsl #16\n fmov s16, w23\n" // as many, of 1/60 s
        AT("bg3_physics_most") "ldr w17, [x16]\n cmp w17, #1\n b.ls 1f\n cmp w0, #1\n b.le 1f\n"
        "add w22, w0, w17\n sub w22, w22, #1\n udiv w22, w22, w17\n"      // so few that none is longer than allowed, all alike
        "scvtf s17, w0\n fmul s16, s16, s17\n scvtf s17, w22\n fdiv s16, s16, s17\n"
        "1: str w22, [x4, #44]\n str s16, [x4, #0x1a0]\n cmp w0, #0\n b.le 2f\n"
        AT("bg3_physics_jobs") "mov w17, #1\n stadd w17, [x16]\n" AT("bg3_physics_wanted") "stadd w0, [x16]\n" AT("bg3_physics_made") "stadd w22, [x16]\n"
        "2: mov w0, w22\n mov x28, x7\n" AT("bg3_physics_go_on") "ldr x16, [x16]\n br x16\n");

int bg3_physics_step_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_PHYSICS_STEP");
    const int most = e ? atoi(e) : 0;
    if (most < 2) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != STEPS) i++;
    int fits = i < fns;
    for (int k = 0; fits && k < PLACES; k++) fits = (uint64_t)f[i].off + place[k].at + 16 <= code_size && !memcmp(code + f[i].off + place[k].at, place[k].is, 16);
    if (!fits) {
        fprintf(stderr, "[physics] the job isn't what was expected; it stays as it was\n");
        return 0;
    }
    uint8_t *const job = code + f[i].off;
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t to = (uint64_t)(uintptr_t)bg3_physics_step_hook;
    bg3_physics_go_on = runs_at + f[i].off + COUNT_AT + 16;
    memcpy(job + COUNT_AT, jump, 8), memcpy(job + COUNT_AT + 8, &to, 8);
    for (int k = 1; k < PLACES; k++) memcpy(job + place[k].at, length, 8);
    g_most = bg3_physics_most = most > 3 ? 3 : (uint32_t)most;
    fprintf(stderr, "[physics] steps of up to %u/60 s\n", g_most);
    return 1;
}
void bg3_physics_step_frame(void) {
    static uint32_t frame;
    if (!g_most) return;
    __atomic_store_n(&bg3_physics_most, bg3_ab_off("physics") ? 1 : g_most, __ATOMIC_RELAXED);
    if (++frame % 600) return;
    const uint32_t jobs = __atomic_exchange_n(&bg3_physics_jobs, 0, __ATOMIC_RELAXED), wanted = __atomic_exchange_n(&bg3_physics_wanted, 0, __ATOMIC_RELAXED);
    fprintf(stderr, "[physics] 600 frames: %u jobs, %u steps instead of %u\n", jobs, __atomic_exchange_n(&bg3_physics_made, 0, __ATOMIC_RELAXED), wanted);
}
