// While a level loads, the game can come across the camera of a timeline (a cutscene, a dialogue) before the scene that belongs to it. It looks for
// the scene in a table, finds nothing, and reads from address 0: a crash just before the world appears (Mac, twice in the night of
// 2026-12-27, both times ecl::TimelineCameraSystem, 1421e7010, with the same scene).
//
// A few instructions earlier the game has a way for timelines without a scene: the camera isn't given one. A scene that isn't
// found goes that way now, and the log tells of it. BG3_TIMELINE_SCENE=0 leaves the game as it is;
// 2 takes every scene for missing, to try that way.
//
// The branch that is taken when nothing is found can't reach our code, so it goes to 16 bytes in the same function that are never used: the way
// for an address that isn't a multiple of 8, of a number in the table's head, which always is one.
#include "timeline_scene.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, HEAD = 0x2234, FOUND = 0x2254, WITHOUT = 0x238c, NOTHING = 0x3b30, SPARE = 0x6c10 };
static const uint64_t SYSTEM = 0x1421e7010;
static const struct { uint32_t at, n, is[4]; } form[] = {
    {HEAD, 2, {0x53000b9b /* ubfx w27, w28, #0, #3 */, 0x35024edb /* cbnz w27, SPARE */}},
    {FOUND, 2, {0xea02005f /* tst x2, x2 */, 0x5400c6c0 /* b.eq NOTHING */}},
    {WITHOUT, 2, {0xf9402480 /* ldr x0, [x4, #72] */, 0xf9400c85 /* ldr x5, [x4, #24] */}},
    {NOTHING, 2, {0x5280000f /* mov w15, #0 */, 0x17fff9d4 /* b, back to where it is read */}},
};
uint64_t bg3_timeline_scene_on;
extern char bg3_timeline_scene_hook[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define AT(s) "adrp x16, _" s "@PAGE\n add x16, x16, _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define AT(s) "adrp x16, " s "\n add x16, x16, :lo12:" s "\n"
#endif
// The game's registers are in x0 to x15 and v0 to v15, the number of the scene in w1. Where it goes on, all that it needs is read again from the
// stack, but for x3 to x5, x13 and the vector registers; this is rare, so everything is kept.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_timeline_scene_hook") "\n" SYM("bg3_timeline_scene_hook") ":\n"
        "stp x29, x30, [sp, #-416]!\n mov x29, sp\n stp x0, x1, [sp, #16]\n stp x2, x3, [sp, #32]\n stp x4, x5, [sp, #48]\n stp x6, x7, [sp, #64]\n"
        "stp x8, x9, [sp, #80]\n stp x10, x11, [sp, #96]\n stp x12, x13, [sp, #112]\n stp x14, x15, [sp, #128]\n str x18, [sp, #144]\n"
        "stp q0, q1, [sp, #160]\n stp q2, q3, [sp, #192]\n stp q4, q5, [sp, #224]\n stp q6, q7, [sp, #256]\n"
        "stp q8, q9, [sp, #288]\n stp q10, q11, [sp, #320]\n stp q12, q13, [sp, #352]\n stp q14, q15, [sp, #384]\n"
        "mov w0, w1\n bl " SYM("bg3_timeline_no_scene") "\n"
        "ldp q0, q1, [sp, #160]\n ldp q2, q3, [sp, #192]\n ldp q4, q5, [sp, #224]\n ldp q6, q7, [sp, #256]\n"
        "ldp q8, q9, [sp, #288]\n ldp q10, q11, [sp, #320]\n ldp q12, q13, [sp, #352]\n ldp q14, q15, [sp, #384]\n"
        "ldp x0, x1, [sp, #16]\n ldp x2, x3, [sp, #32]\n ldp x4, x5, [sp, #48]\n ldp x6, x7, [sp, #64]\n ldp x8, x9, [sp, #80]\n ldp x10, x11, [sp, #96]\n"
        "ldp x12, x13, [sp, #112]\n ldp x14, x15, [sp, #128]\n ldp x29, x30, [sp], #416\n" AT("bg3_timeline_scene_on") "ldr x16, [x16]\n br x16\n");

__attribute__((used)) void bg3_timeline_no_scene(uint32_t scene) {
    static uint32_t times;
    const uint32_t n = __atomic_add_fetch(&times, 1, __ATOMIC_RELAXED);
    if (!(n & (n - 1))) fprintf(stderr, "[timeline] scene 0x%x isn't there yet: its camera goes without (%u times so far); the game would have crashed\n", scene, n);
}

int bg3_timeline_scene_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_TIMELINE_SCENE");
    if (e && !atoi(e)) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != SYSTEM) i++;
    int fits = i < fns && (uint64_t)f[i].off + SPARE + 16 <= code_size;
    uint8_t *start = fits ? code + f[i].off : NULL;
    for (size_t k = 0; fits && k < sizeof form / sizeof *form; k++) fits = !memcmp(start + form[k].at, form[k].is, form[k].n * 4);
    if (!fits) {
        fprintf(stderr, "[timeline] the system isn't what was expected; it stays as it was\n");
        return 0;
    }
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */}, way = (SPARE - FOUND - 4) / 4, branch = e && atoi(e) == 2 ? 0x14000000 | way /* b */ : 0x54000000 | way << 5 /* b.eq */;
    const uint64_t to = (uint64_t)(uintptr_t)bg3_timeline_scene_hook;
    bg3_timeline_scene_on = runs_at + f[i].off + WITHOUT;
    memcpy(start + SPARE, jump, 8), memcpy(start + SPARE + 8, &to, 8);
    memcpy(start + FOUND + 4, &branch, 4);
    return 1;
}
