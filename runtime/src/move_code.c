// Moves the translated game by whole multiples of 4 GiB. The translation has the game's addresses in it, all of which start
// with 0x1 in their upper half, and only that half changes. They come in three forms:
//   - 8 bytes behind a function, which it loads
//   - movz x, #high, lsl 16; movk x, #1, lsl 32: the start of 64 KiB, to which an access adds the rest
//   - in functions from the other code generator, movk x, #1, lsl 32 somewhere after the lower parts
// The game also has a few numbers that look like that. They are listed here, because nothing in the code tells them apart.
//
// Checked for this version of the game against a second translation that was made for 4 GiB higher (tests/move_code_check.c):
// 373,316 functions have the same instructions, apart from branches to other functions; the 1,912 from the other code generator,
// which doesn't always arrange them the same way, have the same addresses in them. Check again when the game or the translator changes.
#include "move_code.h"
#include <stddef.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn;
static const struct { uint64_t fn; uint64_t number; } g_number[] = {
    {0x143f23fe0, 0x143506473}, {0x1451538e0, 0x143506473}, {0x145153ad0, 0x143506473}, {0x145153da0, 0x143506473}, // "sdPC", 1
    {0x14596a540, 0x141535445}, {0x147294740, 0x141dd7600}, {0x14647aa80, 0x142c80000}, {0x14647aa80, 0x142700000}, // the last two: 100.0f, 1 and 60.0f, 1
};

static int in_game(uint64_t a, const MoveImage *image, int images) {
    for (int i = 0; i < images; i++) if (a >= image[i].at && a - image[i].at <= image[i].size) return 1;
    return 0;
}
static uint64_t function_at(const Fn *f, uint32_t count, uint64_t off) { // only for the rare case
    const Fn *best = NULL;
    for (uint32_t i = 0; i < count; i++) if (f[i].off <= off && (!best || f[i].off > best->off)) best = &f[i];
    return best ? best->va : 0;
}
// The lower half of a constant that is finished at w[i] by a movk of register x. Its parts may be further up, and in between it
// may have been copied to another register or kept on the stack. Returns 0 if they can't be found.
enum { ON_STACK = 64, FAR = 4096 };
static int lower_half(const uint32_t *w, uint32_t i, uint32_t *half) {
    uint32_t in = w[i] & 31, high = 0; // where it is: a register, or ON_STACK + its place there
    int have_high = 0;
    for (uint32_t k = i; k-- && i - k < FAR;) {
        const uint32_t p = w[k], to = p & 31, part = p >> 5 & 0xffff;
        if (in >= ON_STACK) {
            if ((p & 0xffc003e0) == 0xf90003e0 && ON_STACK + (p >> 10 & 0xfff) * 8 == in) in = to; // str x, [sp, #]
            else if ((p & 0xfff00fe0) == 0xf80003e0 && ON_STACK + (p >> 12 & 0xff) == in) in = to; // stur x, [sp, #]
            continue;
        }
        if (to != in) continue;
        const uint32_t op = p & 0xffe00000;
        if (op == 0xf2a00000 && !have_high) high = part, have_high = 1;                  // movk x, #, lsl 16
        else if (op == 0xd2a00000 && !have_high) return *half = part << 16, 1;            // movz x, #, lsl 16
        else if (op == 0xd2800000) return *half = high << 16 | part, 1;                   // movz x, #
        else if ((p & 0xffe0ffe0) == 0xaa0003e0) in = p >> 16 & 31;                       // mov x, x
        else if ((p & 0xffc003e0) == 0xf94003e0) in = ON_STACK + (p >> 10 & 0xfff) * 8;   // ldr x, [sp, #]
        else if ((p & 0xfff00fe0) == 0xf84003e0) in = ON_STACK + (p >> 12 & 0xff);        // ldur x, [sp, #]
    }
    return 0;
}
MoveCount bg3_move_code(const void *fns, uint32_t count, uint8_t *code, uint64_t size, const MoveImage *image, int images, uint64_t by) {
    MoveCount n = {0};
    uint32_t *w = (uint32_t *)code;
    const uint32_t up = (uint32_t)(by >> 32), words = (uint32_t)(size / 4);
    for (uint32_t i = 1; i < words; i++) {
        uint32_t half;
        const int literal = w[i] == 1 && i & 1; // never an instruction
        if (literal) half = w[i - 1];
        else if ((w[i] & 0xffffffe0) != 0xf2c00020) continue;
        else if (!lower_half(w, i, &half)) {
            n.lost++;
            continue;
        }
        const uint64_t a = 1ull << 32 | half;
        if (!in_game(a, image, images)) continue;
        int number = 0;
        for (size_t k = 0; k < sizeof g_number / sizeof *g_number && !number; k++)
            number = g_number[k].number == a && function_at(fns, count, (uint64_t)i * 4) == g_number[k].fn;
        if (number) {
            n.left++;
            continue;
        }
        if (literal) w[i] = 1 + up, n.literals++;
        else {
            if (w[i - 1] == (0xd2a00000 | (half >> 16) << 5 | (w[i] & 31))) n.pairs++;
            else n.others++;
            w[i] = (w[i] & ~(0xffffu << 5)) | (1 + up) << 5;
        }
    }
    return n;
}
