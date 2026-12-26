// The game keeps its things in groups: all with the same components are in one. A system asks for the things with certain components, and
// goes through all groups that have them. Most of those are empty, but to see that the game reads a number in each, and in a level as
// large as Act 3's that number is hardly ever in the cache: 0.2 microseconds each time, one after the other.
//
//   BG3_QUICK_GROUPS=1  empty groups are left out here, and the numbers of the groups to come are fetched ahead. With BG3_AB=groups:<seconds>
//                       in turns with the game's own way.
//   BG3_QUICK_GROUPS=2  also counts the groups looked at and left out.
//
// Four functions do the search, called from 3,159 places. Each has the same loop, and starts it with the same four instructions: which
// group comes next (one more than the last), and whether the search is over. The hook is there. It moves "the last" on to the last of the
// empty ones, and the game goes on with the one behind it, or finds that there is none. So what the game finds is the same.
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
uint64_t bg3_groups_empty, bg3_groups_searches;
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
// +0x30 the groups, 64 bytes each, with a pointer to the group itself at +0x30. That one: +0x110 its kinds, +0x1ec how many things.
// Free here: x16, x17, x22, x23, x27, x28 and the flags. AHEAD groups are fetched ahead; at the start of a search the first ones, too.
#define AHEAD "6"
#define FETCH(entry, by) "ldr x28, [" entry ", #" by "*64+48]\n prfm pldl1keep, [x28, #0x1e8]\n prfm pldl1keep, [x28, #0x110]\n"
#define HOOK(n, r) \
    ".p2align 4\n.globl " SYM("bg3_groups_hook_" n) "\n" SYM("bg3_groups_hook_" n) ":\n" \
    AT("x16", "bg3_groups_on") "ldr w16, [x16]\n cbz w16, 9f\n" \
    "ldrb w17, [x7, #0xe0]\n ldr x22, [x7, #8]\n cbnz w17, 9f\n cbz x22, 9f\n" \
    "ldr x17, [x22, #0x30]\n ldr w22, [x22, #0x2c]\n ldr w16, [x7, #0xd8]\n cbz x17, 9f\n ldr x23, [x7, #0x20]\n" \
    "add w16, w16, #1\n tbnz w16, #31, 9f\n cmp w16, w22\n b.ge 9f\n cbnz w16, 1f\n" \
    "cmp w22, #" AHEAD "\n b.lt 1f\n" FETCH("x17", "1") FETCH("x17", "2") FETCH("x17", "3") FETCH("x17", "4") FETCH("x17", "5") \
    "1: add x27, x17, x16, lsl #6\n add w28, w16, #" AHEAD "\n cmp w28, w22\n b.ge 2f\n" FETCH("x27", AHEAD) \
    "2: ldr x28, [x27, #48]\n ldr w27, [x28, #0x1ec]\n cmp w27, #0\n b.le 3f\n" \
    "ldr x28, [x28, #0x110]\n bics xzr, x23, x28\n b.eq 4f\n" \
    "3: add w16, w16, #1\n cmp w16, w22\n b.lt 1b\n" \
    "4: ldr w17, [x7, #0xd8]\n sub w16, w16, #1\n str w16, [x7, #0xd8]\n" \
    AT("x22", "bg3_groups_count") "ldr w22, [x22]\n cbz w22, 9f\n" \
    "sub w17, w16, w17\n" AT("x22", "bg3_groups_empty") "stadd x17, [x22]\n mov x17, #1\n" AT("x22", "bg3_groups_searches") "stadd x17, [x22]\n" \
    "9: ldrsw x" r ", [x7, #0xd8]\n add x" r ", x" r ", #1\n str w" r ", [x7, #0xd8]\n ldrb w0, [x7, #0xe0]\n" \
    AT("x16", "bg3_groups_go_on") "ldr x16, [x16, #8*" n "]\n br x16\n"
__asm__(".text\n" HOOK("0", "5") HOOK("1", "5") HOOK("2", "15") HOOK("3", "15"));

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
    if (n) fprintf(stderr, "[groups] empty groups are left out, and those to come fetched ahead\n");
    return n;
}
void bg3_quick_groups_frame(void) {
    static uint32_t frame;
    if (!g_on) return;
    __atomic_store_n(&bg3_groups_on, !bg3_ab_off("groups"), __ATOMIC_RELAXED);
    if (++frame % 300 || !bg3_groups_count) return;
    const uint64_t empty = __atomic_exchange_n(&bg3_groups_empty, 0, __ATOMIC_RELAXED), searches = __atomic_exchange_n(&bg3_groups_searches, 0, __ATOMIC_RELAXED);
    fprintf(stderr, "[groups] per frame %.0f steps of searches, %.0f empty groups left out\n", (double)searches / 300, (double)empty / 300);
}
