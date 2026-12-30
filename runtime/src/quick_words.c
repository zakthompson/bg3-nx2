// The game reads its rules (spells, items, conditions: the "stats") from text and takes each line apart into words. What holds the words has room for 32 of
// 4 KiB, for the line and for the separators, and before each line all 135 KiB of it are set to zero. That is a quarter of the time in which the
// console loads the game's module: 5.7 s of 23 (log 580).
//
//   BG3_QUICK_WORDS=1  only the first 64 bytes of each word are set to zero, and the line and the separators behind them: 6 KiB.
//
// A word is written with its zero at the end, so that nobody sees what lies behind it, and one that isn't used is empty as before.
#include "quick_words.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __APPLE__
#define SYM(s) "_" s
#else
#define SYM(s) s
#endif

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, WORDS = 32, WORD = 4096, REST = 0x1100, AT = 0x24, CALL = 0x38, BEHIND = 0x50 };
static const uint64_t TAKE_APART = 0x142fd00d0;
extern char bg3_words_hook[];
// In place of the call of memset: x7 is where the words begin. x0 to x2, x6 to x11 and the vector registers belong to whoever is called.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_words_hook") "\n" SYM("bg3_words_hook") ":\n"
        "movi v0.2d, #0\n mov x0, x7\n mov w1, #32\n"
        "1: stp q0, q0, [x0]\n stp q0, q0, [x0, #32]\n add x0, x0, #4096\n subs w1, w1, #1\n b.ne 1b\n"
        "mov w1, #68\n" // the rest, 64 bytes at a time
        "2: stp q0, q0, [x0]\n stp q0, q0, [x0, #32]\n add x0, x0, #64\n subs w1, w1, #1\n b.ne 2b\n"
        "mov x0, x7\n ret\n");
_Static_assert(WORDS == 32 && WORD == 4096 && REST == 68 * 64 && WORDS * WORD + REST == 0x21100, "what the game sets to zero");

int bg3_quick_words_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size) {
    const char *e = getenv("BG3_QUICK_WORDS");
    if (!e || !atoi(e)) return 0;
    static const uint32_t before[5] = {0x910020e7 /* add x7, x7, #8 */, 0x52822002 /* mov w2, #0x1100 */, 0x72a00042 /* movk w2, #2, lsl #16 */, 0x52800006 /* mov w6, #0 */, 0xaa0103ef /* mov x15, x1 */};
    static const uint32_t check = 0xeb16021f /* cmp x16, x22 */;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != TAKE_APART) i++;
    uint8_t *const c = i < fns ? code + f[i].off : NULL;
    if (!c || (uint64_t)f[i].off + BEHIND > code_size || memcmp(c + AT, before, sizeof before) || memcmp(c + BEHIND - 8, &check, 4)) {
        fprintf(stderr, "[words] the function isn't what was expected; it stays as it was\n");
        return 0;
    }
    const uint64_t to = (uint64_t)(uintptr_t)bg3_words_hook;
    const uint32_t call[3] = {0x58000070 /* ldr x16, 12 bytes on */, 0xd63f0200 /* blr x16 */, 0x14000004 /* b, over the address and the old check */};
    memcpy(c + CALL, call, sizeof call), memcpy(c + CALL + 12, &to, 8);
    return 1;
}
