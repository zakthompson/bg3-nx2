// The two jobs that everything in the drawing waits for last go through long lists of things to draw (142884800, 1423aae30: Act 3's slow places). An entry
// (48 bytes) points to the thing and to its material, and both lie anywhere in the memory; one address that is in no cache takes 205 ns.
//
//   BG3_DRAWS_AHEAD=1  asks for both of the entry after the next one, and for what the next one points to in turn. Nothing but the caches
//                      changes. With BG3_AB=draws:<seconds> in turns with the game's own way.
//
// The function (1423b1be0) has two such loops. The hooks sit where each begins with an entry: the lists' start and the place in it (x13, in
// bytes, as is its end, x5) are in registers. The comparison that is replaced comes last, as what follows needs it.
#include "draws_ahead.h"
#include "vk_ab.h"
#include "keep.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, LOOPS = 2, HOOK = 256 };
static const uint64_t DRAWS = 0x1423b1be0;
static const struct { uint32_t at, is[6]; } place[LOOPS] = { // is: with the two instructions behind the hook
    {0xa8, {0xf94005cc /* ldr x12, [x14, #8] */, 0x8b0d019c /* add x28, x12, x13 */, 0xf9401383 /* ldr x3, [x28, #32] */, 0xeb03001f /* cmp x0, x3 */, 0x54fffe40 /* b.eq */, 0x6a00001f /* tst w0, w0 */}},
    {0x1b8, {0xf9403dcc /* ldr x12, [x14, #120] */, 0x8b0d019c, 0xf9401383, 0xeb03001f, 0x540001e0, 0x6a00001f}},
};
uint64_t bg3_draws_go_on[LOOPS], bg3_draws_on;
static int g_asked;
extern char bg3_draws_hooks[];

#ifdef __APPLE__
#define NEXT(n) "adrp x16, _bg3_draws_go_on@PAGE\n add x16, x16, _bg3_draws_go_on@PAGEOFF\n ldr x16, [x16, #" n "]\n"
#else
#define NEXT(n) "adrp x16, bg3_draws_go_on\n add x16, x16, :lo12:bg3_draws_go_on\n ldr x16, [x16, #" n "]\n"
#endif
#define P(where) " prfm pldl1keep, [" where "]\n"
#define LOOP(list, n)                                                                                                              \
    ".p2align 8\n ldr x12, [x14, #" list "]\n add x28, x12, x13\n ldr x3, [x28, #32]\n" LOAD("x16", "bg3_draws_on")               \
    "cbz x16, 1f\n add x16, x13, #0x60\n cmp x16, x5\n b.hs 1f\n"                                                                  \
    "ldp x17, x22, [x28, #0x60]\n" P("x17") P("x17, #0x48") P("x17, #0x88") P("x17, #0xc8") P("x22, #0x88") P("x22, #0x148") P("x22, #0x1b0") P("x22, #0x1d8") \
    "ldr x17, [x28, #0x30]\n ldr x22, [x17, #0x80]\n" P("x22") P("x22, #0x50") P("x22, #0x88")                                     \
    "1: " NEXT(n) "cmp x0, x3\n br x16\n"
__asm__(".text\n.p2align 8\n.globl " SYM("bg3_draws_hooks") "\n" SYM("bg3_draws_hooks") ":\n" LOOP("8", "0") LOOP("120", "8"));

int bg3_draws_ahead_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_DRAWS_AHEAD");
    if (!e || atoi(e) != 1) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t at = 0;
    for (uint32_t i = 0; i < fns; i++) if (f[i].va == DRAWS) at = f[i].off;
    int fits = at != 0;
    for (int k = 0; fits && k < LOOPS; k++) fits = at + place[k].at + sizeof place[k].is <= code_size && !memcmp(code + at + place[k].at, place[k].is, sizeof place[k].is);
    if (!fits) {
        fprintf(stderr, "[draws] the loops aren't what was expected; they stay as they were\n");
        return 0;
    }
    for (int k = 0; k < LOOPS; k++) {
        const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
        const uint64_t to = (uint64_t)(uintptr_t)(bg3_draws_hooks + HOOK * k);
        bg3_draws_go_on[k] = runs_at + at + place[k].at + 16;
        memcpy(code + at + place[k].at, jump, 8), memcpy(code + at + place[k].at + 8, &to, 8);
    }
    bg3_draws_on = 1, g_asked = 1;
    fprintf(stderr, "[draws] what the next draws need is asked for ahead\n");
    return 1;
}
void bg3_draws_ahead_frame(void) { if (g_asked) __atomic_store_n(&bg3_draws_on, !bg3_ab_off("draws"), __ATOMIC_RELAXED); }
