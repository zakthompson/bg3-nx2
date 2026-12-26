// While the world is played the game's interface goes through a collection of items every frame, and for each one looks whether its
// number is in a list of its own. In Act 3 that list is empty while nothing happens, so every item is fetched, counted up, counted
// down and dropped again: about half a millisecond on GameThread, the one thread that everything else waits for.
//
//   BG3_UI_EMPTY=1  while the list is empty the collection counts as empty too. With BG3_AB=empty:<seconds> in turns with the
//                   game's own way.
//
// An empty collection ends the loop at once, a way that the game's own code has. What the loop does for an item while the list is
// empty leaves nothing behind: the collection holds its items, so counting down never frees one, and what is written to the stack
// is written again before it is read.
//
// The hook sits at the top of the loop, so the list is looked at again before every item, as in the game's code.
#include "ui_loop.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, GOES_ON = 0x18 };
static const uint64_t UPDATE = 0x145fa9070; // the loop is at 0x145fb402b, r14: the collection, [rsp+8]: what has the list, r12d: which item
// How it is translated: with every access in the function ordered, and only with those near an instruction that synchronizes threads.
static const struct { uint32_t loop_at, list_at, loop[8], list[10]; } form[2] = {
    {0x14c14, 0xac, {0xaa0e03e7 /* mov x7, x14 */, 0x910080fc /* add x28, x7, #0x20 */, 0x5300079b /* ubfx w27, w28, #0, #2 */, 0x3522729b /* cbnz w27 */,
                     0x88dfff80 /* ldar w0, [x28] */, 0x14000001 /* b, to the next */, 0x6b00019f /* cmp w12, w0 */, 0x5403036a /* b.ge: done */},
     {0xf9400480 /* ldr x0, [x4, #8] */, 0x9102a07c, 0x53000b9b, 0x35226ebb, 0xc8dfff8f /* ldar x15, [x28] */, 0xf9011c8f /* str x15, [x4, #568] */,
      0x913cb01c /* add x28, x0, #0xf2c */, 0x5300079b, 0x35226e9b, 0x88dfff80 /* ldar w0, [x28] */}},
    {0x107b0, 0x94, {0xaa0e03e7, 0x910080fc, 0x5300079b, 0x351d17fb, 0xb8bfc380 /* ldapr w0, [x28] */, 0x14000001, 0x6b00019f, 0x5402494a},
     {0xf9400480, 0xf940546f /* ldr x15, [x3, #168] */, 0xf9011c8f, 0xb98f2c00 /* ldrsw x0, [x0, #0xf2c] */, 0xea00001f /* tst x0, x0 */, 0x54000500 /* b.eq */,
      0xf9400482, 0xf9479041, 0xf9479847, 0x8b000c26}}};
uint64_t bg3_ui_go_on;
uint32_t bg3_ui_leaves, bg3_ui_items, bg3_ui_left, bg3_ui_looked; // on just now; items not looked at, loops left, items looked at
static int g_on;
extern char bg3_ui_loop_hook[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define AT(s) "adrp x16, _" s "@PAGE\n add x16, x16, _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define AT(s) "adrp x16, " s "\n add x16, x16, :lo12:" s "\n"
#endif
// The game's registers are in x0 to x15. x16, x17, x22 and x23 are the translator's own and free here; x27 and x28 it sets before each use.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_ui_loop_hook") "\n" SYM("bg3_ui_loop_hook") ":\n"
        "mov x7, x14\n add x28, x7, #0x20\n ubfx w27, w28, #0, #2\n"
        "ldar w0, [x28]\n"
        "ldr x17, [x4, #8]\n ldr w17, [x17, #0xf2c]\n cbnz w17, 1f\n"
        AT("bg3_ui_leaves") "ldr w17, [x16]\n cbz w17, 1f\n"
        AT("bg3_ui_items") "sub w17, w0, w12\n stadd w17, [x16]\n"
        AT("bg3_ui_left") "mov w17, #1\n stadd w17, [x16]\n"
        "mov w0, #0\n b 2f\n"
        "1: " AT("bg3_ui_looked") "mov w17, #1\n stadd w17, [x16]\n"
        "2: " AT("bg3_ui_go_on") "ldr x16, [x16]\n br x16\n");

int bg3_ui_loop_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_UI_EMPTY");
    if (!e || atoi(e) != 1) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != UPDATE) i++;
    uint64_t at = 0;
    for (int k = 0; k < 2 && i < fns && !at; k++) {
        const uint64_t l = (uint64_t)f[i].off + form[k].loop_at;
        if (l + form[k].list_at + sizeof form[k].list <= code_size && !memcmp(code + l, form[k].loop, sizeof form[k].loop) &&
            !memcmp(code + l + form[k].list_at, form[k].list, sizeof form[k].list)) at = l;
    }
    if (!at) {
        fprintf(stderr, "[ui] the loop isn't what was expected; it stays as it was\n");
        return 0;
    }
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t to = (uint64_t)(uintptr_t)bg3_ui_loop_hook;
    bg3_ui_go_on = runs_at + at + GOES_ON;
    memcpy(code + at, jump, 8), memcpy(code + at + 8, &to, 8);
    bg3_ui_leaves = 1, g_on = 1;
    fprintf(stderr, "[ui] items aren't compared with an empty list\n");
    return 1;
}
void bg3_ui_loop_frame(void) {
    static uint32_t frame;
    if (!g_on) return;
    __atomic_store_n(&bg3_ui_leaves, !bg3_ab_off("empty"), __ATOMIC_RELAXED);
    if (++frame % 300) return;
    const uint32_t items = __atomic_exchange_n(&bg3_ui_items, 0, __ATOMIC_RELAXED), left = __atomic_exchange_n(&bg3_ui_left, 0, __ATOMIC_RELAXED);
    fprintf(stderr, "[ui] 300 frames: %u times left with %u items in all, %u items looked at\n", left, items, __atomic_exchange_n(&bg3_ui_looked, 0, __ATOMIC_RELAXED));
}
