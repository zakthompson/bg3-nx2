// PhysX finds what a ray or a shape hits by a tree of boxes. As soon as anything in it moves, it builds a new tree beside the old
// one, a little with every step, and when that is done, the next. In Act 3 something always moves, so it never stops building.
//
//   BG3_TREE_RATE=<factor>  2 to 16: so many times less of it with each step. With BG3_AB=tree:<seconds> in turns with the game's own.
//
// PhysX has a setting for this itself (dynamicTreeRebuildRateHint). What is found stays the same: the old tree gets every movement
// until the new one is there, only its boxes fit less well after a while, and what is new meanwhile is looked for in a small tree
// of its own. So a query may cost a little more.
//
// The function that builds gets how much to do as an argument. The hook at its start divides that, only for the steps in between.
// PhysX steers towards a number of steps per tree: when one is done, it compares the steps it took with that number and does a little
// more or less with each step from then on. So the second hook multiplies the number it compares with, or PhysX would slowly undo the first.
#include "tree_rate.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, BACK = 0x10 };
static const uint64_t BUILD = 0x14572d720; // AABBTree::progressiveBuild(rdi: the tree, rsi, rdx, ecx: 0 begins, 1 goes on, r8d: how much to do)
static const uint32_t start[9] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */,
                                  0xa9bf388d /* stp x13, x14, [x4, #-16]! */, 0xa9bf3083 /* stp x3, x12, [x4, #-16]! */,
                                  0xd100a084 /* sub x4, x4, #0x28 */, 0xaa0603ef /* mov x15, x6 */, 0xaa0703e3 /* mov x3, x7 */,
                                  0x7100043f /* cmp w1, #1 */, 0x54000a40 /* b.eq */};
static const uint64_t DONE = 0x14573a180; // AABBPruner: a tree is done; +0x44 the steps it took, +0x194 the number wanted, +0x19c how much more to do
enum { DONE_AT = 0x120, DONE_FEWER = 0x130, DONE_MORE = 0x138 };
static const uint32_t done[10] = {0xb9419461 /* ldr w1, [x3, #404] */, 0xb9404476 /* ldr w22, [x3, #68] */, 0x6b0102df /* cmp w22, w1 */,
                                  0x54000068 /* b.hi DONE_MORE */, 0x12800000 /* mov w0, #-1 */, 0x54000082 /* b.cs, the same */,
                                  0xb9419c76 /* ldr w22, [x3, #412] */, 0x0b0002d8 /* add w24, w22, w0 */, 0xb9019c78 /* str w24, [x3, #412] */,
                                  0xf9401862 /* ldr x2, [x3, #48] */};
uint64_t bg3_tree_more, bg3_tree_fewer;
uint64_t bg3_tree_go_on;
uint32_t bg3_tree_factor, bg3_tree_steps, bg3_tree_work, bg3_tree_done; // factor 0: off just now
static uint32_t g_factor;
extern char bg3_tree_hook[], bg3_tree_done_hook[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define AT(s) "adrp x16, _" s "@PAGE\n add x16, x16, _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define AT(s) "adrp x16, " s "\n add x16, x16, :lo12:" s "\n"
#endif
// The game's registers are in x0 to x15. x16, x17, x22 and x23 are the translator's own and free here.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_tree_hook") "\n" SYM("bg3_tree_hook") ":\n"
        "cmp w1, #1\n b.ne 1f\n"
        AT("bg3_tree_factor") "ldr w17, [x16]\n cbz w17, 2f\n udiv w8, w8, w17\n add w8, w8, #1\n"
        "2: " AT("bg3_tree_steps") "mov w17, #1\n stadd w17, [x16]\n"
        AT("bg3_tree_work") "stadd w8, [x16]\n"
        "1: stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n"
        AT("bg3_tree_go_on") "ldr x16, [x16]\n br x16\n"
        ".p2align 4\n.globl " SYM("bg3_tree_done_hook") "\n" SYM("bg3_tree_done_hook") ":\n"
        AT("bg3_tree_done") "mov w17, #1\n stadd w17, [x16]\n"
        "ldr w1, [x3, #404]\n ldr w22, [x3, #68]\n mov w23, w1\n"
        AT("bg3_tree_factor") "ldr w17, [x16]\n cbz w17, 1f\n mul w23, w1, w17\n"
        "1: cmp w22, w23\n b.hi 2f\n" // what follows needs the flags: nothing below changes them
        AT("bg3_tree_fewer") "ldr x16, [x16]\n br x16\n"
        "2: " AT("bg3_tree_more") "ldr x16, [x16]\n br x16\n");

static void jump(uint8_t *from, const char *to) {
    const uint32_t code[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t at = (uint64_t)(uintptr_t)to;
    memcpy(from, code, 8), memcpy(from + 8, &at, 8);
}

int bg3_tree_rate_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_TREE_RATE");
    const int factor = e ? atoi(e) : 0;
    if (!factor) return 0;
    if (factor < 2 || factor > 16) {
        fprintf(stderr, "[tree] BG3_TREE_RATE=%s isn't 2 to 16; the search trees stay as they were\n", e);
        return 0;
    }
    const Fn *f = (const Fn *)(meta + HEADER);
    uint32_t i = 0, k = 0;
    while (i < fns && f[i].va != BUILD) i++;
    while (k < fns && f[k].va != DONE) k++;
    if (i == fns || (uint64_t)f[i].off + sizeof start > code_size || memcmp(code + f[i].off, start, sizeof start) || k == fns ||
        (uint64_t)f[k].off + DONE_AT + sizeof done > code_size || memcmp(code + f[k].off + DONE_AT, done, sizeof done)) {
        fprintf(stderr, "[tree] the code that builds isn't what was expected; the search trees stay as they were\n");
        return 0;
    }
    bg3_tree_go_on = runs_at + f[i].off + BACK;
    bg3_tree_fewer = runs_at + f[k].off + DONE_FEWER, bg3_tree_more = runs_at + f[k].off + DONE_MORE;
    jump(code + f[i].off, bg3_tree_hook), jump(code + f[k].off + DONE_AT, bg3_tree_done_hook);
    bg3_tree_factor = g_factor = (uint32_t)factor;
    fprintf(stderr, "[tree] PhysX builds its search trees %d times slower\n", factor);
    return 1;
}
void bg3_tree_rate_frame(void) {
    static uint32_t frame;
    if (!g_factor) return;
    __atomic_store_n(&bg3_tree_factor, bg3_ab_off("tree") ? 0 : g_factor, __ATOMIC_RELAXED);
    if (++frame % 300) return;
    const uint32_t steps = __atomic_exchange_n(&bg3_tree_steps, 0, __ATOMIC_RELAXED), work = __atomic_exchange_n(&bg3_tree_work, 0, __ATOMIC_RELAXED);
    const uint32_t trees = __atomic_exchange_n(&bg3_tree_done, 0, __ATOMIC_RELAXED);
    fprintf(stderr, "[tree] 300 frames: %u steps of %.0f on average, %u trees done\n", steps, steps ? (double)work / steps : 0, trees);
}
