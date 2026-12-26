// With every frame the game looks at the clock and moves everything by the time since the last look. With a picture in reserve
// (vk_buffer.c) the pictures are shown at even distances, but the looks at the clock are not: a frame of 40 ms and one of 26 are both
// seen for 33.3, and what moves would seem to go faster and slower.
//
//   BG3_EVEN_TIME=1   while the screen holds the rate: each step is as long as a picture is shown, plus a tenth of what the game's clock
//                     is behind the real one. It is never further away than 60 ms, so a game that is too slow for long gets the real steps.
//                     BG3_AB=time:<seconds> takes turns with the game's own. BG3_SHOWN_LOG=1 logs the steps, in tenths of ms; those of
//                     the game's own are negative there.
//
// The hook is in the function that makes the step, after its look at the clock (gettimeofday to +0xf8 of the app; the last one is at +0x108).
#include "even_time.h"
#include "vk_ab.h"
#include "vk_buffer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, AT_LOOK = 0x5c, BACK = 0x6c, FURTHEST = 60000 }; // us
static const uint64_t STEP = 0x142d1b730;
static const uint32_t look_code[6] = {0xf9408061 /* ldr x1, [x3, #256] */, 0xf9408877 /* ldr x23, [x3, #272] */, 0xcb170021 /* sub x1, x1, x23 */,
                                      0xf9407c60 /* ldr x0, [x3, #248] */, 0xf9408477 /* ldr x23, [x3, #264] */, 0xcb170000 /* sub x0, x0, x23 */};
uint64_t bg3_even_go_on;
static int g_log;
extern char bg3_even_hook[];

void bg3_even_step(int64_t *look) { // seconds and microseconds of this look and of the last
    static int even; // the last look isn't the real time
    const int64_t real = look[0] * 1000000 + look[1], last = look[2] * 1000000 + look[3];
    const int rate = bg3_buffer_rate(), off = bg3_ab_off("time");
    int64_t now = real;
    if (rate && !off) {
        now = last + 1000000 / rate;
        now += (real - now) / 10;
        if (now < real - FURTHEST) now = real - FURTHEST;
        if (now > real + FURTHEST) now = real + FURTHEST;
    }
    if (even && now < last + 1000) now = last + 1000; // time doesn't stand still or go back when the turns change
    even = now != real;
    look[0] = now / 1000000, look[1] = now % 1000000;
    if (!g_log) return;
    static char line[900];
    static int n, count;
    const int64_t step = now - last;
    n += snprintf(line + n, sizeof line - (size_t)n, " %s%d", off ? "-" : "", (int)(step < 0 ? 0 : step > 999900 ? 9999 : step / 100));
    if (++count % 100) return;
    fprintf(stderr, "[step] to %d:%s\n", count, line);
    n = 0;
}

#ifdef __APPLE__
#define SYM(s) "_" s
#define AT(s) "adrp x16, _" s "@PAGE\n add x16, x16, _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define AT(s) "adrp x16, " s "\n add x16, x16, :lo12:" s "\n"
#endif
// The game's registers are in x0 to x15, x4 is its stack. Its v0 to v15 needn't be kept: it has just come back from a call itself.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_even_hook") "\n" SYM("bg3_even_hook") ":\n"
        "sub sp, sp, #144\n stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n stp x8, x9, [sp, #64]\n"
        "stp x10, x11, [sp, #80]\n stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n str x30, [sp, #128]\n"
        "add x0, x3, #0xf8\n bl " SYM("bg3_even_step") "\n"
        "ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n ldp x8, x9, [sp, #64]\n"
        "ldp x10, x11, [sp, #80]\n ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n ldr x30, [sp, #128]\n add sp, sp, #144\n"
        "ldr x1, [x3, #256]\n ldr x23, [x3, #272]\n sub x1, x1, x23\n ldr x0, [x3, #248]\n"
        AT("bg3_even_go_on") "ldr x16, [x16]\n br x16\n");

int bg3_even_time_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_EVEN_TIME"), *log = getenv("BG3_SHOWN_LOG");
    if (!e || !atoi(e)) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != STEP) i++;
    if (i == fns || (uint64_t)f[i].off + AT_LOOK + sizeof look_code > code_size || memcmp(code + f[i].off + AT_LOOK, look_code, sizeof look_code)) {
        fprintf(stderr, "[step] the code that makes the time step isn't what was expected; it stays as it was\n");
        return 0;
    }
    g_log = log && atoi(log);
    bg3_even_go_on = runs_at + f[i].off + BACK;
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t to = (uint64_t)(uintptr_t)bg3_even_hook;
    memcpy(code + f[i].off + AT_LOOK, jump, 8), memcpy(code + f[i].off + AT_LOOK + 8, &to, 8);
    fprintf(stderr, "[step] even time steps while the screen holds the rate\n");
    return 1;
}
