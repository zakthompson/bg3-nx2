// The game keeps its things in groups: all with the same components are in one. A system asks for the things with certain components, and
// goes through all groups that have them: in Act 3 10,000 to 17,000 steps per frame. For each group the game reads some numbers in it, and
// from there follows two tables to the things themselves. In a level as large as Act 3's hardly any of that is in the cache, and every
// miss is waited for, one after the other: 0.2 microseconds each.
//
//   BG3_QUICK_GROUPS=1  the groups to come are fetched ahead, and with them the tables of the group found and of the one behind it. With
//                       BG3_AB=groups:<seconds> in turns with the game's own way.
//   BG3_QUICK_GROUPS=2  also counts, for each of the four functions.
//
// Four functions do the search, called from 3,159 places. Two of them only want groups in which something has changed. Each has the same
// loop, and starts it with the same four instructions: which group comes next (one more than the last), and whether the search is over.
// The hook is there. Groups that the game would leave out (empty, or nothing changed) it leaves out right there: it moves "the last" on to
// the last of those, and the game goes on with the one behind it, or finds that there is none. So what the game finds is the same.
#include "quick_groups.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, FUNCTIONS = 4, WITHIN = 0x200 };
static const struct { uint64_t va; uint32_t reg; } search[FUNCTIONS] = {{0x142194350, 5}, {0x1423f85f0, 5}, {0x142335450, 15}, {0x142739b20, 15}};
uint64_t bg3_groups_go_on[FUNCTIONS];
uint32_t bg3_groups_on, bg3_groups_count; // just now; to be counted
uint64_t bg3_groups_counts[FUNCTIONS][4]; // searches begun, groups in their lists, steps, groups left out
static int g_on;
extern char bg3_groups_hook_0[], bg3_groups_hook_1[], bg3_groups_hook_2[], bg3_groups_hook_3[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define AT(r, s) "adrp " r ", _" s "@PAGE\n add " r ", " r ", _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define AT(r, s) "adrp " r ", " s "\n add " r ", " r ", :lo12:" s "\n"
#endif
// x7, the search: +8 the list of groups, +0x20 which kinds the caller needs, +0xd8 the last group, +0xe0 over. The list: +0x2c how many,
// +0x30 the groups, 64 bytes each, with a pointer to the group itself at +0x30. That one: +0x110 its kinds, +0x138 and +0x148 tables with a
// pointer for every 64 things, +0x144 how many of those, +0x1ec how many things, +0x2f0 32 bytes of marks for what has changed.
// Free here: x16, x17, x22, x23, x27, x28 and the flags. x16: which group, x17: the groups, x22: how many, x23: the kinds needed.
#define AHEAD "6"
#define GROUP(r, which) "add " r ", x17, " which ", lsl #6\n ldr " r ", [" r ", #48]\n"
#define FETCH "prfm pldl1keep, [x28, #0x110]\n prfm pldl1keep, [x28, #0x148]\n prfm pldl1keep, [x28, #0x1e8]\n"
// Follows a table of the group in x28 to its first entry. Only for groups with something in them, whose tables the game reads, too.
#define TABLE(at) "ldr x27, [x28, #" at "]\n cbz x27, 8f\n ldr x27, [x27]\n prfm pldl1keep, [x27]\n"
#define TABLES "ldr w27, [x28, #0x144]\n cmp w27, #0\n b.le 8f\n" TABLE("0x148") TABLE("0x138")
// What differs: all groups, or only those with changes (there most are left out, so nothing is followed for the one behind).
#define ALL_FETCH ""
#define ALL_FOUND "b 4f\n"
#define ALL_NEXT "add w27, w16, #1\n cmp w27, w22\n b.ge 8f\n" GROUP("x28", "x27") "ldr w27, [x28, #0x1ec]\n cmp w27, #0\n b.le 8f\n" TABLES
#define CHANGED_FETCH "prfm pldl1keep, [x28, #0x2f0]\n prfm pldl1keep, [x28, #0x300]\n"
#define MARK(at) "ldr x27, [x28, #" at "]\n cbnz x27, 4f\n"
#define CHANGED_FOUND MARK("0x2f0") MARK("0x2f8") MARK("0x300") MARK("0x308")
#define CHANGED_NEXT ""
#define ADD(r) "stadd " r ", [x28]\n add x28, x28, #8\n"
#define HOOK(n, r, WHICH) \
    ".p2align 4\n.globl " SYM("bg3_groups_hook_" n) "\n" SYM("bg3_groups_hook_" n) ":\n" \
    AT("x16", "bg3_groups_on") "ldr w16, [x16]\n cbz w16, 9f\n" \
    "ldrb w17, [x7, #0xe0]\n ldr x22, [x7, #8]\n cbnz w17, 9f\n cbz x22, 9f\n" \
    "ldr x17, [x22, #0x30]\n ldr w22, [x22, #0x2c]\n ldr w16, [x7, #0xd8]\n cbz x17, 9f\n ldr x23, [x7, #0x20]\n" \
    "add w16, w16, #1\n tbnz w16, #31, 9f\n cmp w16, w22\n b.ge 9f\n cbnz w16, 1f\n" \
    /* a new search: the first groups */ \
    "mov w27, #0\n" \
    "0: " GROUP("x28", "x27") FETCH WHICH##_FETCH "add w27, w27, #1\n cmp w27, w22\n ccmp w27, #" AHEAD ", #0, lt\n b.lt 0b\n" \
    AT("x28", "bg3_groups_count") "ldr w28, [x28]\n cbz w28, 1f\n" \
    AT("x28", "bg3_groups_counts") "add x28, x28, #32*" n "\n mov x27, #1\n" ADD("x27") ADD("x22") \
    /* from here on: is this one left out? */ \
    "1: add w27, w16, #" AHEAD "\n cmp w27, w22\n b.ge 2f\n" GROUP("x28", "x27") FETCH WHICH##_FETCH \
    "2: " GROUP("x28", "x16") "ldr w27, [x28, #0x1ec]\n cmp w27, #0\n b.le 3f\n" \
    "ldr x27, [x28, #0x110]\n bics xzr, x23, x27\n b.ne 3f\n" WHICH##_FOUND \
    "3: add w16, w16, #1\n cmp w16, w22\n b.lt 1b\n b 5f\n" \
    "4: " TABLES "8: " WHICH##_NEXT "8:\n" \
    "5: ldr w17, [x7, #0xd8]\n sub w16, w16, #1\n str w16, [x7, #0xd8]\n" \
    AT("x28", "bg3_groups_count") "ldr w28, [x28]\n cbz w28, 9f\n" \
    "sub w17, w16, w17\n" AT("x28", "bg3_groups_counts") "add x28, x28, #32*" n "+16\n mov x27, #1\n" ADD("x27") ADD("x17") \
    "9: ldrsw x" r ", [x7, #0xd8]\n add x" r ", x" r ", #1\n str w" r ", [x7, #0xd8]\n ldrb w0, [x7, #0xe0]\n" \
    AT("x16", "bg3_groups_go_on") "ldr x16, [x16, #8*" n "]\n br x16\n"
__asm__(".text\n" HOOK("0", "5", ALL) HOOK("1", "5", ALL) HOOK("2", "15", CHANGED) HOOK("3", "15", CHANGED));

int bg3_quick_groups_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_QUICK_GROUPS"), *hook[FUNCTIONS] = {bg3_groups_hook_0, bg3_groups_hook_1, bg3_groups_hook_2, bg3_groups_hook_3};
    const int how = e ? atoi(e) : 0;
    if (how != 1 && how != 2) return 0;
    const Fn *f = (const Fn *)(const void *)(meta + HEADER);
    int n = 0;
    for (int k = 0; k < FUNCTIONS; k++) {
        const uint32_t r = search[k].reg;
        const uint32_t head[4] = {0xb980d8e0 | r /* ldrsw xr, [x7, #216] */, 0x91000400 | r << 5 | r /* add xr, xr, #1 */, 0xb900d8e0 | r /* str wr, [x7, #216] */,
                                  0x394380e0 /* ldrb w0, [x7, #224] */};
        uint32_t i = 0;
        while (i < fns && f[i].va != search[k].va) i++;
        if (i == fns) continue;
        for (uint64_t at = f[i].off; at < f[i].off + WITHIN && at + 16 <= code_size; at += 4) {
            if (memcmp(code + at, head, 16)) continue;
            const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
            const uint64_t to = (uint64_t)(uintptr_t)hook[k];
            bg3_groups_go_on[k] = runs_at + at + 16;
            memcpy(code + at, jump, 8), memcpy(code + at + 8, &to, 8);
            n++;
            break;
        }
    }
    if (n < FUNCTIONS) fprintf(stderr, "[groups] only %d of the %d searches are what was expected\n", n, FUNCTIONS);
    g_on = n > 0, bg3_groups_on = 1, bg3_groups_count = how == 2;
    if (n) fprintf(stderr, "[groups] the groups to come are fetched ahead\n");
    return n;
}
void bg3_quick_groups_frame(void) {
    static uint32_t frame;
    if (!g_on) return;
    __atomic_store_n(&bg3_groups_on, !bg3_ab_off("groups"), __ATOMIC_RELAXED);
    if (++frame % 300 || !bg3_groups_count) return;
    for (int k = 0; k < FUNCTIONS; k++) {
        double c[4];
        for (int i = 0; i < 4; i++) c[i] = (double)__atomic_exchange_n(&bg3_groups_counts[k][i], 0, __ATOMIC_RELAXED) / 300;
        if (c[0] > 0) fprintf(stderr, "[groups] %llx per frame: %.0f searches, %.1f groups each, %.0f steps, %.0f groups left out\n", (unsigned long long)search[k].va, c[0], c[1] / c[0], c[2], c[3]);
    }
}
