// With each save the game packs a preview picture as WebP, on its main thread, straight out of the memory the graphics chip wrote it to.
// libwebp reads it one byte at a time. On the console that memory isn't in the processor's caches, so every byte is fetched by itself:
// about four fifths of the 890 ms the main thread computes for a save went into that (log 377, 1280x720).
//
//   BG3_SAVE_PICTURE=1  copies the picture into ordinary memory first, in one go, and lets the game pack the copy
//
// Before that the game renders the scene eight times in a row for this picture (0x36682f0, "mov eax, 8"), 35 ms each on the console. That
// has to stay: with three the picture is nearly black, with two darker still (tried on the Mac).
//
// The hook sits at the beginning of 0x14321da80(where to, what kind of picture, pixels, their size, bytes per row, ...), which packs one
// picture. The game's registers: rdx = x2, rcx = x1, rsi = x6, its stack = x4. The function takes its return address from the game's
// stack itself, so that is left as it is; only x30 leads back here first.
#include "save_picture.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, ELSEWHERE = 0x208 };
#define PACK 0x14321da80u
static const uint32_t is[4] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xb94018d6 /* ldr w22, [x6, #24] */, 0x710006df /* cmp w22, #1 */, 0x54000fec /* b.gt 0x208 */};
uint64_t bg3_save_picture_on[2]; // where the function goes on, and where its last instruction under the hook leads to
extern char bg3_save_picture_hook[];

__attribute__((used)) void *bg3_save_picture_copy(const void *pixels, uint64_t size) {
    if (!pixels || !size || size > 64 << 20) return NULL; // a 4K picture has 32 MiB
    void *own = malloc(size);
    if (!own) return NULL;
    const uint64_t t = os_monotonic_ns();
    memcpy(own, pixels, size);
    fprintf(stderr, "[save] a picture of %llu KiB copied in %.1f ms\n", (unsigned long long)size >> 10, (double)(os_monotonic_ns() - t) / 1e6);
    return own;
}
__attribute__((used)) void bg3_save_picture_done(void *own) { free(own); }

#ifdef __APPLE__
#define SYM(s) "_" s
#define AT(r, s) "adrp " r ", _" s "@PAGE\n add " r ", " r ", _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define AT(r, s) "adrp " r ", " s "\n add " r ", " r ", :lo12:" s "\n"
#endif
// x86 keeps rbx, rbp and r12 to r15 (x3, x5, x12 to x15) over a call, C doesn't; x19 to x28 C keeps. No argument is in a vector register.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_save_picture_hook") "\n" SYM("bg3_save_picture_hook") ":\n"
        "sub sp, sp, #176\n stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n stp x8, x9, [sp, #64]\n"
        "stp x10, x11, [sp, #80]\n stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n str x30, [sp, #128]\n"
        "mov x0, x2\n bl " SYM("bg3_save_picture_copy") "\n str x0, [sp, #136]\n mov x16, x0\n"
        "ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n ldp x8, x9, [sp, #64]\n"
        "ldp x10, x11, [sp, #80]\n ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n"
        "cmp x16, #0\n csel x2, x2, x16, eq\n bl 1f\n"
        // back from the function: its answer and what it kept for its caller
        "stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n stp x16, x17, [sp, #64]\n"
        "stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n stp q0, q1, [sp, #144]\n"
        "ldr x0, [sp, #136]\n bl " SYM("bg3_save_picture_done") "\n"
        "ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n ldp x16, x17, [sp, #64]\n"
        "ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n ldp q0, q1, [sp, #144]\n ldr x30, [sp, #128]\n add sp, sp, #176\n ret\n"
        // the instructions under the hook
        "1: stp x29, x30, [sp, #-16]!\n" AT("x16", "bg3_save_picture_on") "ldr w22, [x6, #24]\n cmp w22, #1\n b.gt 2f\n ldr x16, [x16]\n br x16\n"
        "2: ldr x16, [x16, #8]\n br x16\n");

int bg3_save_picture_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_SAVE_PICTURE");
    if (!e || atoi(e) != 1) return 0;
    const Fn *f = (const Fn *)(const void *)(meta + HEADER);
    for (uint32_t i = 0; i < fns; i++) {
        if (f[i].va != PACK) continue;
        const uint64_t at = f[i].off;
        if (at + ELSEWHERE + 4 > code_size || memcmp(code + at, is, sizeof is)) break;
        const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
        const uint64_t to = (uint64_t)(uintptr_t)bg3_save_picture_hook;
        bg3_save_picture_on[0] = runs_at + at + 16, bg3_save_picture_on[1] = runs_at + at + ELSEWHERE;
        memcpy(code + at, jump, 8), memcpy(code + at + 8, &to, 8);
        fprintf(stderr, "[save] the picture of a save is packed from ordinary memory\n");
        return 1;
    }
    fprintf(stderr, "[save] the function that packs the picture isn't what was expected; it stays as it was\n");
    return 0;
}
