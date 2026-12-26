// The game keeps its entities by kind, and a query knows which kinds it is about. Whoever walks through a query goes from kind to kind and
// looks whether there is anything of it, whether anything has been changed, and where its first page is. Each look goes to another place in
// memory, and the next one only begins when the last is done. In Act 3 all threads together spend more than 4 ms per frame in these loops
// and GameThread 1.5, more than half of it waiting for the memory.
//
//   BG3_KINDS_AHEAD=1  goes over the kinds that have nothing for the query here, and meanwhile asks for the memory of those that come
//                      next. With BG3_AB=kinds:<seconds> in turns with the game's own way.
//
// Asking ahead alone gained nothing (fetch_ahead.c, log 111). What is new here is that kinds without anything for the query are passed over.
//
// The hooks sit at the head of the loops. They only move the number of the kind forward to the one before the next that passes the game's
// first tests; the game then goes on with that one as always and tests it again. So nothing changes but the time.
//
// The walk (x7): +8 the query, +0x20 the kinds of components it has to have, +0xd8 the number of the kind, +0xe0 it is over. The query: +0x2c
// how many kinds, +0x30 the list with 64 bytes for each, of these +0x30 the kind. The kind: +0x40 and +0x148 its pages, +0x110 the components it
// doesn't have, +0x1ec how many entities, +0x2f0 (32 bytes) which components have been changed.
#include "kinds_ahead.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, WALKS = 4, HOOK = 512 };
static const struct { uint64_t fn; uint32_t at, reg; } walk[WALKS] = {{0x142194350, 0x24, 5}, {0x1423f85f0, 0x24, 5}, {0x142739b20, 0xa4, 15}, {0x142335450, 0x24, 15}}; // the last two ask for what has been changed
uint64_t bg3_kinds_on[WALKS]; // where each goes on
uint32_t bg3_kinds_off;       // just now the game's own way
extern char bg3_kinds_hooks[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define ADDR(r, s) "adrp " r ", _" s "@PAGE\n add " r ", " r ", _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define ADDR(r, s) "adrp " r ", " s "\n add " r ", " r ", :lo12:" s "\n"
#endif
#define SOON_0(k) "prfm pldl1keep, [" k ", #488]\n prfm pldl1keep, [" k ", #272]\n"
#define SOON_1(k) SOON_0(k) "prfm pldl1keep, [" k ", #752]\n prfm pldl1keep, [" k ", #768]\n"
#define TEST_0
#define TEST_1 "add x28, x23, #752\n ldp x27, x23, [x28]\n orr x27, x27, x23\n ldp x23, x28, [x28, #16]\n orr x27, x27, x23\n orr x27, x27, x28\n cbz x27, 3f\n"
// Free here: x0, which the game sets next, x16, x17, x22, x23, x27 and x28.
// x16: the number of the kind, x17: how many are left with it, x22: its entry in the list, x0: what it has to have
#define WALK(n, reg, changed)                                                                                                       \
    ".p2align 9\n" ADDR("x16", "bg3_kinds_off") "ldr w16, [x16]\n cbnz w16, 9f\n"                                                   \
    "ldrb w0, [x7, #224]\n cbnz w0, 9f\n ldr x28, [x7, #8]\n cbz x28, 9f\n ldr x22, [x28, #48]\n cbz x22, 9f\n"                      \
    "ldrsw x17, [x28, #44]\n ldrsw x16, [x7, #216]\n add x16, x16, #1\n sub x17, x17, x16\n add x22, x22, x16, lsl #6\n ldr x0, [x7, #32]\n" \
    "cmp x17, #4\n b.lt 1f\n ldr x27, [x22, #112]\n" SOON_##changed("x27") "ldr x27, [x22, #176]\n" SOON_##changed("x27") "ldr x27, [x22, #240]\n" SOON_##changed("x27") \
    "1: cmp x17, #0\n b.le 8f\n cmp x17, #4\n b.le 2f\n ldr x27, [x22, #304]\n" SOON_##changed("x27")                               \
    "2: ldr x23, [x22, #48]\n ldr w27, [x23, #492]\n cmp w27, #0\n b.le 3f\n ldr x27, [x23, #272]\n bic x27, x0, x27\n cbnz x27, 3f\n" TEST_##changed \
    /* this one passes: the pages of the next */                                                                                    \
    "cmp x17, #1\n b.le 8f\n ldr x23, [x22, #112]\n ldr x27, [x23, #328]\n prfm pldl1keep, [x27]\n ldr x27, [x23, #64]\n prfm pldl1keep, [x27]\n b 8f\n" \
    "3: add x22, x22, #64\n sub x17, x17, #1\n add x16, x16, #1\n b 1b\n"                                                          \
    "8: sub x16, x16, #1\n str w16, [x7, #216]\n"                                                                                   \
    "9: ldrsw " reg ", [x7, #216]\n add " reg ", " reg ", #1\n str w" reg "_, [x7, #216]\n ldrb w0, [x7, #224]\n"                   \
    ADDR("x16", "bg3_kinds_on") "ldr x16, [x16, #8*" n "]\n br x16\n"
__asm__(".text\n wx5_ .req w5\n wx15_ .req w15\n.p2align 9\n.globl " SYM("bg3_kinds_hooks") "\n" SYM("bg3_kinds_hooks") ":\n"
        WALK("0", "x5", 0) WALK("1", "x5", 0) WALK("2", "x15", 1) WALK("3", "x15", 1));

int bg3_kinds_ahead_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_KINDS_AHEAD");
    if (!e || atoi(e) < 1) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t at[WALKS];
    uint32_t found = 0;
    for (uint32_t i = 0; i < fns; i++)
        for (int k = 0; k < WALKS; k++) if (f[i].va == walk[k].fn) at[k] = f[i].off + (uint64_t)walk[k].at, found |= 1u << k;
    int fits = found == (1u << WALKS) - 1;
    for (int k = 0; fits && k < WALKS; k++) {
        const uint32_t r = walk[k].reg, is[4] = {0xb980d8e0 | r /* ldrsw xr, [x7, #216] */, 0x91000400 | r << 5 | r /* add xr, xr, #1 */, 0xb900d8e0 | r /* str wr, [x7, #216] */, 0x394380e0 /* ldrb w0, [x7, #224] */};
        fits = at[k] + 16 <= code_size && !memcmp(code + at[k], is, 16);
    }
    if (!fits) {
        fprintf(stderr, "[kinds] the walks through the entities aren't what was expected; they stay as they were\n");
        return 0;
    }
    for (int k = 0; k < WALKS; k++) {
        const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
        const uint64_t to = (uint64_t)(uintptr_t)(bg3_kinds_hooks + HOOK * k);
        bg3_kinds_on[k] = runs_at + at[k] + 16;
        memcpy(code + at[k], jump, 8), memcpy(code + at[k] + 8, &to, 8);
    }
    fprintf(stderr, "[kinds] walks through the entities ask for their memory ahead\n");
    return 1;
}
void bg3_kinds_ahead_frame(void) { __atomic_store_n(&bg3_kinds_off, (uint32_t)bg3_ab_off("kinds"), __ATOMIC_RELAXED); }
