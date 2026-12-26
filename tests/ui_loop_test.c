// The hook in the loop of the interface: a stand-in with the same instructions that counts how many items it fetches.
#include "../platform/os/os.h"
#include "../runtime/src/ui_loop.c"
#include <assert.h>

static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "empty") && g_off; }
static uint64_t g_code, g_stack[80];
static uint32_t g_ui[0x1000 / 4], g_items[16];
static int empties_at = -1; // the list becomes empty with this item
static uint32_t run(uint32_t from, uint32_t items, uint32_t in_list) { // which item it ended with
    g_stack[1] = (uint64_t)(uintptr_t)g_ui, g_items[8] = items, g_ui[0xf2c / 4] = in_list;
    register uint64_t x4 __asm__("x4") = (uint64_t)(uintptr_t)g_stack, x9 __asm__("x9") = g_code, x12 __asm__("x12") = from;
    register uint64_t x14 __asm__("x14") = (uint64_t)(uintptr_t)g_items, x1 __asm__("x1") = 1, x3 __asm__("x3") = 3, x15 __asm__("x15") = 15;
    register uint64_t x10 __asm__("x10") = (uint64_t)empties_at;
    __asm__ volatile("blr x9" : "+r"(x4), "+r"(x9), "+r"(x12), "+r"(x14), "+r"(x1), "+r"(x3), "+r"(x15), "+r"(x10)
                     :: "x0", "x7", "x16", "x17", "x22", "x23", "x27", "x28", "x30", "cc", "memory");
    assert(x4 == (uint64_t)(uintptr_t)g_stack && x14 == (uint64_t)(uintptr_t)g_items && x1 == 1 && x3 == 3 && x15 == 15);
    return (uint32_t)x12;
}
static void try_form(int k) {
    const uint32_t LOOP_AT = form[k].loop_at, LIST_AT = form[k].list_at;
    const uint32_t *loop = form[k].loop, *list = form[k].list;
    unsetenv("BG3_UI_EMPTY"), g_off = 0, empties_at = -1;
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{0x140001000, 0, 0}, {UPDATE, 0x40, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    enum { SIZE = 0x18000 };
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    uint8_t *w = (uint8_t *)code.rw + 0x40 + LOOP_AT;
    const uint64_t at = (uint64_t)(uintptr_t)code.exec;
    const uint32_t nop = 0xd503201f;
    for (int i = 0; i < 0x100 / 4; i++) memcpy(w + i * 4, &nop, 4);
    assert(!bg3_ui_loop_code(meta, 2, code.rw, SIZE, at)); // nobody asked for it
    setenv("BG3_UI_EMPTY", "1", 1);
    assert(!bg3_ui_loop_code(meta, 2, code.rw, SIZE, at) && !memcmp(w, &nop, 4)); // something else is there
    memcpy(w, loop, sizeof form[k].loop);
    assert(!bg3_ui_loop_code(meta, 2, code.rw, SIZE, at) && !memcmp(w, loop, sizeof form[k].loop)); // the list is looked up in another way
    memcpy(w + LIST_AT, list, sizeof form[k].list);
    assert(!bg3_ui_loop_code(meta, 1, code.rw, SIZE, at) && !bg3_ui_loop_code(meta, 2, code.rw, 0x40 + LOOP_AT + 0x80, at)); // not there, or cut off
    assert(bg3_ui_loop_code(meta, 2, code.rw, SIZE, at) && memcmp(w, loop, 16) && !memcmp(w + 16, loop + 4, 16));
    // What follows: the end of the loop, and for each item one more in x12; when it is number x10, the list is emptied.
    const uint32_t rest[] = {0x5400012a /* b.ge, 9 on: ret */, 0xeb0a019f /* cmp x12, x10 */, 0x540000a1 /* b.ne, 5 on */, 0xf9400490 /* ldr x16, [x4, #8] */,
                             0x913cb210 /* add x16, x16, #0xf2c */, 0xb900021f /* str wzr, [x16] */, nop, 0x1100058c /* add w12, w12, #1 */,
                             0x17fffff1 /* b, 15 back: the loop's start */, 0xd65f03c0 /* ret */};
    memcpy(w + 0x1c, rest, sizeof rest);
    assert(!os_code_seal(&code));
    g_code = at + 0x40 + LOOP_AT;

    assert(run(0, 7, 3) == 7 && bg3_ui_looked == 8 && !bg3_ui_left); // the list has something: every item, and the look that ends it
    assert(run(0, 7, 0) == 0 && bg3_ui_left == 1 && bg3_ui_items == 7);
    assert(run(0, 0, 0) == 0 && run(0, 0, 3) == 0); // nothing to look at
    empties_at = 2;
    assert(run(0, 7, 3) == 3 && bg3_ui_left == 3 && bg3_ui_items == 7 + 4); // from then on it is empty
    empties_at = -1;
    g_off = 1, bg3_ui_loop_frame(), assert(run(0, 7, 0) == 7); // as the game does it
    g_off = 0, bg3_ui_loop_frame(), assert(run(0, 7, 0) == 0);
    for (int i = 2; i < 300; i++) bg3_ui_loop_frame();
    assert(!bg3_ui_looked && !bg3_ui_left && !bg3_ui_items);
}
int main(void) {
    try_form(0), try_form(1);
    puts("ok");
}
