// The hook where PhysX builds its search trees: a stand-in with the same first instructions that gives back what it was called with.
#include "../platform/os/os.h"
#include "../runtime/src/tree_rate.c"
#include <assert.h>

static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "tree") && g_off; }
static uint64_t g_stack[16], g_code;
static uint32_t work(uint32_t progress, uint32_t amount) { // what the function sees as its share
    register uint64_t x0 __asm__("x0") = 0, x1 __asm__("x1") = progress, x3 __asm__("x3") = 3, x4 __asm__("x4") = (uint64_t)(uintptr_t)(g_stack + 16);
    register uint64_t x5 __asm__("x5") = 5, x6 __asm__("x6") = 6, x7 __asm__("x7") = 7, x8 __asm__("x8") = amount, x9 __asm__("x9") = g_code;
    register uint64_t x12 __asm__("x12") = 12, x13 __asm__("x13") = 13, x14 __asm__("x14") = 14, x15 __asm__("x15") = 15;
    __asm__ volatile("blr x9" : "+r"(x0), "+r"(x1), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7), "+r"(x8), "+r"(x9), "+r"(x12), "+r"(x13), "+r"(x14), "+r"(x15) :: "x2", "x16", "x17", "x30", "cc", "memory");
    const uint64_t got = x0, at = x4;
    assert(x1 == progress && x3 == 3 && x5 == 5 && x6 == 6 && x7 == 7 && x12 == 12 && x13 == 13 && x14 == 14 && x15 == 15);
    assert(at == (uint64_t)(uintptr_t)(g_stack + 16));
    return (uint32_t)got;
}
// The end of a tree: how PhysX changes how much it does with each step.
static uint64_t g_done;
static int change(uint32_t took, uint32_t wanted) {
    static uint32_t pruner[0x200 / 4];
    pruner[0x44 / 4] = took, pruner[0x194 / 4] = wanted, pruner[0x19c / 4] = 100;
    register uint64_t x0 __asm__("x0") = 1, x1 __asm__("x1") = 0, x3 __asm__("x3") = (uint64_t)(uintptr_t)pruner, x9 __asm__("x9") = g_done;
    __asm__ volatile("blr x9" : "+r"(x0), "+r"(x1), "+r"(x3), "+r"(x9) :: "x2", "x16", "x17", "x22", "x23", "x24", "x30", "cc", "memory");
    assert(x1 == wanted && x3 == (uint64_t)(uintptr_t)pruner && pruner[0x44 / 4] == took && pruner[0x194 / 4] == wanted);
    return (int)pruner[0x19c / 4] - 100;
}
int main(void) {
    static uint8_t meta[HEADER + 3 * sizeof(Fn)];
    const Fn f[3] = {{0x140001000, 0, 0}, {BUILD, 0x40, 0}, {DONE, 0x400, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    OsCode code;
    assert(!os_code_alloc(&code, 0x4000));
    uint32_t *w = (uint32_t *)(void *)((uint8_t *)code.rw + 0x40);
    const uint64_t at = (uint64_t)(uintptr_t)code.exec;
    for (int i = 0; i < 0x800 / 4; i++) w[i] = 0xd503201f; // nop
    assert(!bg3_tree_rate_code(meta, 3, code.rw, 0x4000, at)); // nobody asked for it
    setenv("BG3_TREE_RATE", "4", 1);
    assert(!bg3_tree_rate_code(meta, 3, code.rw, 0x4000, at) && w[0] == 0xd503201f); // something else is there
    memcpy(w, start, sizeof start);
    assert(!bg3_tree_rate_code(meta, 3, code.rw, 0x4000, at) && w[0] == start[0]); // only one of the two places is right
    uint32_t *d = (uint32_t *)(void *)((uint8_t *)code.rw + 0x400 + DONE_AT);
    memcpy(d, done, sizeof done), d[sizeof done / 4] = 0xd65f03c0; // ret
    const uint32_t rest[] = {0x2a0803e0 /* mov w0, w8 */, 0x9100a084 /* add x4, x4, #0x28 */, 0xa8c13083 /* ldp x3, x12, [x4], #16 */, 0xa8c1388d /* ldp x13, x14, [x4], #16 */,
                             0xa8c1148f /* ldp x15, x5, [x4], #16 */, 0xa8c17bfd /* ldp x29, x30, [sp], #16 */, 0xd65f03c0 /* ret */};
    memcpy(w + 5, rest, sizeof rest); // instead of what follows the frame
    assert(!bg3_tree_rate_code(meta, 3, code.rw, 0x4000, at)); // nearly the same isn't enough
    memcpy(w, start, sizeof start);
    static const char *const wrong[] = {"0", "1", "17", "-4", "x"};
    for (int i = 0; i < 5; i++) setenv("BG3_TREE_RATE", wrong[i], 1), assert(!bg3_tree_rate_code(meta, 3, code.rw, 0x4000, at) && w[0] == start[0]);
    setenv("BG3_TREE_RATE", "4", 1);
    assert(bg3_tree_rate_code(meta, 3, code.rw, 0x4000, at) && w[0] != start[0]);
    memcpy(w + 5, rest, sizeof rest);
    assert(!os_code_seal(&code));
    g_code = at + 0x40, g_done = at + 0x400 + DONE_AT;

    assert(work(0, 1000) == 1000 && !bg3_tree_steps); // the beginning
    assert(work(1, 1000) == 251 && work(1, 3) == 1 && work(1, 0) == 1); // never nothing, or it wouldn't end
    assert(bg3_tree_steps == 3 && bg3_tree_work == 253);
    assert(change(401, 100) == 1 && change(400, 100) == 0 && change(399, 100) == -1 && change(101, 100) == -1 && bg3_tree_done == 4);
    g_off = 1, bg3_tree_rate_frame(), assert(work(1, 1000) == 1000);
    assert(change(101, 100) == 1 && change(100, 100) == 0 && change(99, 100) == -1); // as the game does it
    g_off = 0, bg3_tree_rate_frame(), assert(work(1, 1000) == 251);
    for (int i = 2; i < 300; i++) bg3_tree_rate_frame();
    assert(!bg3_tree_steps && !bg3_tree_work && !bg3_tree_done);
    puts("ok");
}
