// The game has switched off the garbage collector that its Lua 5.3 runs by itself, and orders 100 to 400 steps of it with every
// tick instead, for each of its script states. When a round ends, the next tick begins another, though nothing is left to find:
// on the Nautiloid the scripts hold 2543 KiB before and after each round. That took 14.6% of the time in the game's own code.
//
// So a round begins only when the scripts hold half as much again as after the last one, much as Lua itself would do it. A round
// under way goes on as before. Every 512th order is carried out in any case, for what scripts keep alive besides memory.
//
// The check sits in the game's function that carries out the orders: a jump replaces four instructions, which run here instead.
#include "lua_lazy.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, AT = 0x2c, BACK = 0x3c, END = 0x4a4 };
static const uint64_t ORDER = 0x1421af690; // (rdi: our object, esi: 2 for steps, edx: how many)
static const uint32_t start[4] = {0xd2800020 /* mov x0, #1 */, 0xf2f00000 /* movk x0, #0x8000, lsl #48 */, 0xaa0703e3 /* mov x3, x7 */, 0x52800001 /* mov w1, #0 */};
static const uint32_t end = 0x9100a084; // add x4, x4, #40: where the function leaves

uint64_t bg3_lua_go_on, bg3_lua_leave;
uint32_t bg3_lua_wait, bg3_lua_orders; // bg3_lua_wait: whether to wait for garbage
extern char bg3_lua_check[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define LOAD(r, s) "adrp x16, _" s "@PAGE\n ldr " r ", [x16, _" s "@PAGEOFF]\n"
#define STORE(r, s) "adrp x16, _" s "@PAGE\n str " r ", [x16, _" s "@PAGEOFF]\n"
#else
#define SYM(s) s
#define LOAD(r, s) "adrp x16, " s "\n ldr " r ", [x16, :lo12:" s "]\n"
#define STORE(r, s) "adrp x16, " s "\n str " r ", [x16, :lo12:" s "]\n"
#endif
// Free here: x0, x1 (set by the four instructions), x16, x17, x22 and x23 (the translator's own).
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_lua_check") "\n" SYM("bg3_lua_check") ":\n"
        LOAD("w17", "bg3_lua_wait")
        "cbz w17, 1f\n"
        "ldr x22, [x7, #0x20]\n ldr x22, [x22, #0x30]\n ldr x22, [x22, #0x18]\n" // our object > theirs > lua_State > global_State
        "ldrb w17, [x22, #0x55]\n cmp w17, #7\n b.ne 1f\n"                       // gcstate: 7 is the pause between rounds
        "ldp x0, x1, [x22, #0x10]\n add x0, x0, x1\n"                            // totalbytes + GCdebt: what they hold
        "ldr x1, [x22, #0x28]\n add x1, x1, x1, lsr #1\n cmp x0, x1\n b.ge 1f\n" // GCestimate: what was left after the last round
        LOAD("w17", "bg3_lua_orders")
        "add w17, w17, #1\n"
        STORE("w17", "bg3_lua_orders")
        "tst w17, #511\n b.eq 1f\n"
        LOAD("x16", "bg3_lua_leave")
        "br x16\n"
        "1: mov x0, #1\n movk x0, #0x8000, lsl #48\n mov x3, x7\n mov w1, #0\n"
        LOAD("x16", "bg3_lua_go_on")
        "br x16\n");

int bg3_lua_lazy_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_LUA_LAZY");
    if (!e || !atoi(e)) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != ORDER) i++;
    if (i == fns || (uint64_t)f[i].off + END + 4 > code_size || memcmp(code + f[i].off + AT, start, sizeof start) || memcmp(code + f[i].off + END, &end, 4)) {
        fprintf(stderr, "[lua] the collector isn't what was expected; it stays as it was\n");
        return 0;
    }
    bg3_lua_go_on = runs_at + f[i].off + BACK, bg3_lua_leave = runs_at + f[i].off + END, bg3_lua_wait = 1;
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t to = (uint64_t)(uintptr_t)bg3_lua_check;
    memcpy(code + f[i].off + AT, jump, 8), memcpy(code + f[i].off + AT + 8, &to, 8);
    fprintf(stderr, "[lua] collects garbage only when there is some\n");
    return 1;
}

// For measuring only: follows the game's pointers while the game runs.
extern uint64_t g_bg3_moved;
static uint64_t at(uint64_t p) { return p > 0x10000 ? *(volatile uint64_t *)(uintptr_t)p : 0; }
static void tell(void) {
    const uint64_t all = at(at(0x147b8d5f8 + g_bg3_moved) + 0x2a0);
    if (all < 0x10000) return;
    for (int i = 0; i < 2; i++) {
        const uint64_t mine = at(all + 0x98 + 8 * (uint64_t)i), g = mine ? at(at(at(mine + 0x20) + 0x30) + 0x18) : 0;
        if (g < 0x10000) continue;
        const volatile uint8_t *b = (const volatile uint8_t *)(uintptr_t)g;
        fprintf(stderr, "[lua] state %d: %lld KiB, %lld after the last round, phase %d, collects by itself: %s; %u orders skipped\n", i,
                (long long)(at(g + 0x10) + at(g + 0x18)) >> 10, (long long)at(g + 0x28) >> 10, b[0x55], b[0x57] ? "yes" : "no", bg3_lua_orders);
    }
}
void bg3_lua_frame(void) {
    static int log = -1;
    static unsigned frame;
    if (log < 0) {
        const char *e = getenv("BG3_LUA_LOG");
        log = e && atoi(e);
    }
    if (bg3_lua_leave) __atomic_store_n(&bg3_lua_wait, !bg3_ab_off("lua"), __ATOMIC_RELAXED);
    if (log && frame++ % 300 == 0) tell();
}
