// The game loads the interface's pictures when they are first shown, and throws away those that nothing has used for 5 s. So the icons of a character's
// spells and actions are read again each time one comes back to that character, and pop in up to 1.2 s after the wheel.
//
//   BG3_KEEP_ICONS=<seconds>  small pictures, less than 256 pixels wide and high, stay so long after their last use. The large ones, and
//                             those whose size isn't known, go after 5 s as before.
//
// There are three kinds of these pictures (from a file, drawn, streamed); each has the same function that notes the use and winds the clock up again.
#include "keep_icons.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __APPLE__
#define SYM(s) "_" s
#else
#define SYM(s) s
#endif

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64 };
static const struct { uint64_t fn; uint32_t clock; } kind[3] = {{0x146a45420, 0x74}, {0x146a45770, 0x74}, {0x146a45c90, 0x68}}; // and where its clock is
extern char bg3_icon_used_74[], bg3_icon_used_68[];
__attribute__((used)) float bg3_icon_seconds;
#ifdef __APPLE__
#define SECONDS "adrp x17, _bg3_icon_seconds@PAGE\n ldr w17, [x17, _bg3_icon_seconds@PAGEOFF]\n"
#else
#define SECONDS "adrp x17, bg3_icon_seconds\n ldr w17, [x17, :lo12:bg3_icon_seconds]\n"
#endif
// x7 the picture (width at 0x30, height at 0x34), w6 whether it is in use. x16, x17, x22 and x23 are the translator's own; it ends as the game's function does.
#define USED(clock) \
    ".globl " SYM("bg3_icon_used_" clock) "\n.p2align 4\n" SYM("bg3_icon_used_" clock) ":\n cbz w6, 1f\n" \
    "ldp w22, w23, [x7, #0x30]\n orr w22, w22, w23\n sub w22, w22, #1\n cmp w22, #255\n" \
    "mov w22, #0x40a00000\n" SECONDS "csel w22, w17, w22, lo\n str w22, [x7, #0x" clock "]\n" \
    "1: strb w6, [x7, #0x55]\n ldr x16, [x4], #8\n mov w17, #0\n ret\n"
__asm__(".text\n" USED("74") USED("68"));

int bg3_keep_icons_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size) {
    const char *e = getenv("BG3_KEEP_ICONS");
    const int s = e ? atoi(e) : 0;
    if (s <= 5) return 0;
    bg3_icon_seconds = (float)(s > 86400 ? 86400 : s);
    const Fn *f = (const Fn *)(meta + HEADER);
    int done = 0;
    for (int k = 0; k < 3; k++) {
        const uint32_t there[9] = {0x6a0600df /* tst w6, w6 */, 0x54000080 /* b.eq, over the clock */, 0x52800016 /* mov w22, #0 */, 0x72a81416 /* movk w22, #0x40a0, lsl #16: 5.0 */,
                                   0xb90000f6 | kind[k].clock / 4 << 10 /* str w22, [x7, #clock] */, 0x390154e6 /* strb w6, [x7, #0x55] */, 0xf8408490 /* ldr x16, [x4], #8 */,
                                   0x52800011 /* mov w17, #0 */, 0xd65f03c0 /* ret */};
        uint32_t i = 0;
        while (i < fns && f[i].va != kind[k].fn) i++;
        uint8_t *const c = i < fns ? code + f[i].off : NULL;
        if (!c || (uint64_t)f[i].off + sizeof there > code_size || memcmp(c, there, sizeof there)) {
            fprintf(stderr, "[icons] function %d isn't what was expected; it stays as it was\n", k);
            continue;
        }
        static const uint32_t jump[2] = {0x58000050 /* ldr x16, 8 bytes on */, 0xd61f0200 /* br x16 */};
        const uint64_t to = (uint64_t)(uintptr_t)(kind[k].clock == 0x74 ? bg3_icon_used_74 : bg3_icon_used_68);
        memcpy(c, jump, 8), memcpy(c + 8, &to, 8);
        done++;
    }
    return done;
}
