// The server notes for each cell of the map which things are in it. When a thing moves to another cell, the list of the old one is searched for it from the
// front, one entry after the other. While a level is loaded nearly all things come out of the same cell: 1.7 s of the console's 54 for Act 3 (log 582).
//
//   BG3_QUICK_CELLS=1  the search looks at eight entries at a time. It finds the same one, the first.
//
// The game holds the list's lock for writing meanwhile, so that the order of reading makes no difference.
#include "quick_cells.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __APPLE__
#define SYM(s) "_" s
#else
#define SYM(s) s
#endif

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, SEARCH = 0x2548, AFTER = 0x256c, FOUND = 0x2570 };
static const uint64_t MOVE = 0x14229b3a0;
extern char bg3_cells_hook[];
// x0 the entries, x1 how many (not 0), x14 the one to find, x6 where it is (x1: nowhere). x16, x17, x22, x23 and v16 to v23 are the translator's own.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_cells_hook") "\n" SYM("bg3_cells_hook") ":\n"
        "mov x17, x0\n mov x6, #0\n dup v16.2d, x14\n lsr x22, x1, #3\n cbz x22, 2f\n"
        "1: ldp q17, q18, [x17]\n ldp q19, q20, [x17, #32]\n"
        "cmeq v17.2d, v17.2d, v16.2d\n cmeq v18.2d, v18.2d, v16.2d\n cmeq v19.2d, v19.2d, v16.2d\n cmeq v20.2d, v20.2d, v16.2d\n"
        "orr v17.16b, v17.16b, v18.16b\n orr v19.16b, v19.16b, v20.16b\n orr v17.16b, v17.16b, v19.16b\n"
        "umaxp v17.4s, v17.4s, v17.4s\n fmov x23, d17\n cbnz x23, 2f\n" // among these eight
        "add x17, x17, #64\n add x6, x6, #8\n subs x22, x22, #1\n b.ne 1b\n"
        "2: cmp x6, x1\n b.hs 3f\n ldr x23, [x17], #8\n cmp x23, x14\n b.eq 3f\n add x6, x6, #1\n b 2b\n"
        "3: ret\n");

int bg3_quick_cells_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size) {
    const char *e = getenv("BG3_QUICK_CELLS");
    if (!e || !atoi(e)) return 0;
    static const uint32_t before[11] = {
        0x52800006 /* mov w6, #0 */, 0x8b060c1c /* add x28, x0, x6, lsl #3 */, 0x53000b9b /* ubfx w27, w28, #0, #3 */, 0x3504043b /* cbnz w27, elsewhere */, 0xc8dfff96 /* ldar x22, [x28] */,
        0xeb0e02df /* cmp x22, x14 */, 0x540000a0 /* b.eq, found */, 0x910004c6 /* add x6, x6, #1 */, 0xeb06003f /* cmp x1, x6 */, 0x54ffff01 /* b.ne, the next */, 0x1400027b /* b, it isn't there */};
    const Fn *f = (const Fn *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != MOVE) i++;
    uint8_t *const c = i < fns ? code + f[i].off : NULL;
    if (!c || (uint64_t)f[i].off + FOUND > code_size || memcmp(c + SEARCH - 4, before, sizeof before)) {
        fprintf(stderr, "[cells] the function isn't what was expected; it stays as it was\n");
        return 0;
    }
    const uint64_t to = (uint64_t)(uintptr_t)bg3_cells_hook;
    static const uint32_t call[5] = {0x580000b0 /* ldr x16, 20 bytes on */, 0xd63f0200 /* blr x16 */, 0xeb06003f /* cmp x1, x6 */, 0x540000e1 /* b.ne, found */, 0x14000005 /* b, over the address */};
    _Static_assert(SEARCH + 12 + 7 * 4 == FOUND && SEARCH + 16 + 5 * 4 == AFTER && SEARCH + 20 + 8 <= AFTER, "where the jumps lead");
    memcpy(c + SEARCH, call, sizeof call), memcpy(c + SEARCH + 20, &to, 8);
    return 1;
}
