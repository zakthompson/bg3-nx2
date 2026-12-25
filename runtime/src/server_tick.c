// The game's own server is a thread that works out the rules, the scripts and the people of the level. It doesn't wait for the
// picture: it starts a tick as soon as its shortest time between two has gone by, and tells it how long the last one is ago
// (0.2 s at most). In Act 3 that thread is the busiest of all.
//
//   BG3_SERVER_US=<µs>  the shortest time between two ticks. With BG3_AB=server:<seconds> in turns with the game's own.
//   BG3_SERVER_LOG=1    every 300 frames how many ticks there were
//
// Its loop hands each tick a clock that lies inside the thread's object. A jump at the start of the tick keeps its address.
#include "server_tick.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, BACK = 0x10 };
static const uint64_t TICK = 0x142afc770; // (rdi: the server, rsi: its clock)
static const uint32_t start[4] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf3c8e /* stp x14, x15, [x4, #-16]! */,
                                  0xa9bf348c /* stp x12, x13, [x4, #-16]! */, 0xf81f8c83 /* str x3, [x4, #-8]! */};
uint64_t bg3_server_clock, bg3_server_go_on;
extern char bg3_server_hook[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define AT(s) "adrp x16, _" s "@PAGE\n add x16, x16, _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define AT(s) "adrp x16, " s "\n add x16, x16, :lo12:" s "\n"
#endif
// x16 held the address of the function; the translator's own x22 and x23 are left alone all the same.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_server_hook") "\n" SYM("bg3_server_hook") ":\n"
        AT("bg3_server_clock") "str x6, [x16]\n"
        "stp x29, x30, [sp, #-16]!\n stp x14, x15, [x4, #-16]!\n stp x12, x13, [x4, #-16]!\n str x3, [x4, #-8]!\n"
        AT("bg3_server_go_on") "ldr x16, [x16]\n br x16\n");

int bg3_server_tick_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *us = getenv("BG3_SERVER_US"), *log = getenv("BG3_SERVER_LOG");
    if (!us && !log) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != TICK) i++;
    if (i == fns || (uint64_t)f[i].off + BACK > code_size || memcmp(code + f[i].off, start, sizeof start)) {
        fprintf(stderr, "[server] its tick isn't what was expected; it stays as it was\n");
        return 0;
    }
    bg3_server_go_on = runs_at + f[i].off + BACK;
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t to = (uint64_t)(uintptr_t)bg3_server_hook;
    memcpy(code + f[i].off, jump, 8), memcpy(code + f[i].off + 8, &to, 8);
    return 1;
}
void bg3_server_frame(void) {
    static uint64_t object;
    static int64_t was, want;
    static uint32_t ticks, frame;
    static uint64_t then;
    const uint64_t clock = __atomic_load_n(&bg3_server_clock, __ATOMIC_RELAXED);
    if (!clock) return;
    volatile int64_t *shortest = (volatile int64_t *)(uintptr_t)(clock - 0x48); // the clock is at +0xf8 of the object, this at +0xb0
    const volatile uint32_t *count = (const volatile uint32_t *)(uintptr_t)(clock + 0x10);
    if (clock != object) { // also when another game was loaded
        object = clock, was = *shortest, ticks = *count, then = os_monotonic_ns(), frame = 0;
        const char *e = getenv("BG3_SERVER_US");
        want = e ? atoll(e) : was;
        // It tells a tick of 0.2 s at most, so beyond that the game's time would run slower. This leaves room for a late one.
        const int fits = want >= 0 && want <= 150000;
        fprintf(stderr, "[server] shortest time between ticks: %lld us, to be %lld%s\n", (long long)was, (long long)want, fits ? "" : ": out of bounds, stays as it was");
        if (!fits) want = was;
    }
    const int64_t now = bg3_ab_off("server") ? was : want;
    if (*shortest != now) *shortest = now;
    if (++frame % 300) return;
    const uint64_t t = os_monotonic_ns();
    if (getenv("BG3_SERVER_LOG")) fprintf(stderr, "[server] %.1f ticks per second, %.1f frames\n", (*count - ticks) * 1e9 / (double)(t - then), 300e9 / (double)(t - then));
    ticks = *count, then = t;
}
