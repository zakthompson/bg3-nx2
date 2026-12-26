// Each of the game's systems asks for all entities with certain components. The answer is a list of kinds of entities, and for each
// kind a pointer to what is known about it: how many there are, where their components are. Three functions go from one kind to
// the next that has any entities that will do. In Act 3 that is some 20000 kinds per frame in 3000 lists, nearly all with entities
// (counted on the Mac, together with the game's server). That is one address after the other that can only be known from the last, all over the memory, and
// one that is in no cache takes 205 ns on the console. In the profile of log 100 these functions alone take 1.3 ms per frame on
// GameThread, 1.6 on the server's thread and 0.5 on the workers.
//
//   BG3_FETCH_AHEAD=1  asks for what is known about the kinds to come while the game is still busy with those before them. Nothing
//                      but the caches changes. With BG3_AB=fetch:<seconds> in turns with the game's own way. There are three
//                      steps, one kind later each, as each needs an address from the one before: four kinds ahead what is known
//                      about the kind, two ahead its two tables (0x138: components, 0x148: entities), one ahead what the first
//                      entry of each points to. The last only if there are entities: without, the tables may not be there
//                  =2  counts as well: how many kinds there are, and how many of them have no entities
//
// The hooks sit where the list (64 bytes for each kind, the pointer at 0x30), the place in it and its length are in registers. The
// flags are free there: the comparison before has been used, and the next instruction but three compares again.
#include "fetch_ahead.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, LOOPS = 3, HOOK = 512 };
static const struct { uint64_t fn; uint32_t at, is[6]; } place[LOOPS] = { // is: from two instructions before the hook on
    {0x142194350, 0x70, {0x6b0100bf /* cmp w5, w1 */, 0x54001c2a /* b.ge */, 0xd37ae4a5 /* lsl x5, x5, #6 */, 0x8b05019c /* add x28, x12, x5 */, 0xf9401b82 /* ldr x2, [x28, #48] */, 0xb941ec56 /* ldr w22, [x2, #492] */}},
    {0x1423f85f0, 0x70, {0x6b0100bf, 0x540014aa, 0xd37ae4a5, 0x8b05019c, 0xf9401b88 /* ldr x8, [x28, #48] */, 0xb941ed16 /* ldr w22, [x8, #492] */}},
    {0x142739b20, 0xf0, {0x6b0101ff /* cmp w15, w1 */, 0x54001d2a, 0xd37ae5ef /* lsl x15, x15, #6 */, 0x8b0f01dc /* add x28, x14, x15 */, 0xf9401b81 /* ldr x1, [x28, #48] */, 0xb941ec36 /* ldr w22, [x1, #492] */}},
};
uint64_t bg3_fetch_go_on[LOOPS];
uint32_t bg3_fetch_on, bg3_fetch_did[4]; // on: as in the setting, just now; did: lists begun, kinds in them, kinds looked at, those without entities
static uint32_t g_asked;
extern char bg3_fetch_hooks[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define AT(r, s) "adrp " r ", _" s "@PAGE\n add " r ", " r ", _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define AT(r, s) "adrp " r ", " s "\n add " r ", " r ", :lo12:" s "\n"
#endif
// x17: what is known about a kind. 0x1ec: how many entities; 0x110 to 0x148: which components, where they are; 0x2f0: which have changed.
#define FETCH "prfm pldl1keep, [x17, #0x1c0]\n prfm pldl1keep, [x17, #0x100]\n prfm pldl1keep, [x17, #0x140]\n"
#define LOOP(k, list, place, info, more) ".p2align 9\n" AT("x16", "bg3_fetch_on") "ldr w23, [x16]\n cbz w23, 3f\n cbnz w" place ", 1f\n" \
    "cmp w1, #2\n b.lt 3f\n ldr x17, [" list ", #0x70]\n" FETCH more "cmp w1, #3\n b.lt 3f\n ldr x17, [" list ", #0xb0]\n" FETCH more \
    "cmp w1, #4\n b.lt 3f\n ldr x17, [" list ", #0xf0]\n" FETCH more "b 7f\n" \
    "1: add w16, w" place ", #1\n cmp w16, w1\n b.ge 3f\n add x17, " list ", x16, lsl #6\n ldr x17, [x17, #0x30]\n" \
    "ldr w16, [x17, #0x1ec]\n cmp w16, #1\n b.lt 6f\n ldr x16, [x17, #0x148]\n ldr x17, [x17, #0x138]\n ldr x16, [x16]\n ldr x17, [x17]\n" \
    "prfm pldl1keep, [x16]\n prfm pldl1keep, [x17]\n" \
    "6: add w16, w" place ", #2\n cmp w16, w1\n b.ge 3f\n add x17, " list ", x16, lsl #6\n ldr x17, [x17, #0x30]\n" \
    "ldr x16, [x17, #0x148]\n ldr x17, [x17, #0x138]\n prfm pldl1keep, [x16]\n prfm pldl1keep, [x17]\n" \
    "7: add w16, w" place ", #4\n cmp w16, w1\n b.ge 3f\n add x17, " list ", x16, lsl #6\n ldr x17, [x17, #0x30]\n" FETCH more \
    "3: cmp w23, #2\n b.ne 4f\n" AT("x16", "bg3_fetch_did") "mov w17, #1\n add x16, x16, #8\n stadd w17, [x16]\n cbnz w" place ", 4f\n sub x16, x16, #8\n stadd w17, [x16]\n add x16, x16, #4\n stadd w1, [x16]\n" \
    "4: lsl x" place ", x" place ", #6\n add x28, " list ", x" place "\n ldr " info ", [x28, #0x30]\n ldr w22, [" info ", #0x1ec]\n" \
    "cmp w23, #2\n b.ne 5f\n cmp w22, #0\n b.gt 5f\n" AT("x16", "bg3_fetch_did") "mov w17, #1\n add x16, x16, #12\n stadd w17, [x16]\n" \
    "5: " AT("x16", "bg3_fetch_go_on") "ldr x16, [x16, #8*" k "]\n br x16\n"
__asm__(".text\n.p2align 9\n.globl " SYM("bg3_fetch_hooks") "\n" SYM("bg3_fetch_hooks") ":\n"
        LOOP("0", "x12", "5", "x2", "") LOOP("1", "x12", "5", "x8", "")
        LOOP("2", "x14", "15", "x1", "prfm pldl1keep, [x17, #0x2f0]\n prfm pldl1keep, [x17, #0x300]\n"));

int bg3_fetch_ahead_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_FETCH_AHEAD");
    const int asked = e ? atoi(e) : 0;
    if (asked != 1 && asked != 2) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t at[LOOPS];
    uint32_t found = 0;
    for (uint32_t i = 0; i < fns; i++)
        for (int k = 0; k < LOOPS; k++) if (f[i].va == place[k].fn) at[k] = (uint64_t)f[i].off + place[k].at, found |= 1u << k;
    int fits = found == (1u << LOOPS) - 1;
    for (int k = 0; fits && k < LOOPS; k++) fits = at[k] + 16 <= code_size && !memcmp(code + at[k] - 8, place[k].is, sizeof place[k].is);
    if (!fits) {
        fprintf(stderr, "[fetch] the loops aren't what was expected; they stay as they were\n");
        return 0;
    }
    for (int k = 0; k < LOOPS; k++) {
        const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
        const uint64_t to = (uint64_t)(uintptr_t)(bg3_fetch_hooks + HOOK * k);
        bg3_fetch_go_on[k] = runs_at + at[k] + 16;
        memcpy(code + at[k], jump, 8), memcpy(code + at[k] + 8, &to, 8);
    }
    bg3_fetch_on = g_asked = (uint32_t)asked;
    fprintf(stderr, "[fetch] what is known about the next kinds of entities is asked for ahead\n");
    return 1;
}
void bg3_fetch_ahead_frame(void) {
    static uint32_t frame;
    if (!g_asked) return;
    __atomic_store_n(&bg3_fetch_on, bg3_ab_off("fetch") ? 0 : g_asked, __ATOMIC_RELAXED);
    if (g_asked != 2 || ++frame % 300) return;
    double n[4];
    for (int i = 0; i < 4; i++) n[i] = __atomic_exchange_n(&bg3_fetch_did[i], 0, __ATOMIC_RELAXED) / 300.0;
    fprintf(stderr, "[fetch] 300 frames; per frame: %.0f lists with %.0f kinds, %.0f looked at, %.0f of them without entities\n", n[0], n[1], n[2], n[3]);
}
