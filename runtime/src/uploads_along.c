// Things that stand in the world many times over (grass, stones, fences) are put together in groups by ls::InstancingSystem as the camera gets
// near them, above all when it jumps to the next one in a battle. For each group it fills a buffer on the graphics chip, submits that on its own
// and waits until the chip is through, all of it in the update: first for the lock on submitting, which the drawing or a loading thread may hold,
// then for the chip. In the end battle 50 of the 87 updates over 30 ms had this system in them, with 6 to 40 ms (log 260).
//
// The game has another way for the same uploads: each thread has a small record of its uploads, and with the second byte in it set, they
// go into a list that the drawing sends ahead of the picture, and what they were copied from is given back when that picture is through. One of
// the game's threads always works like that. The hook sets this byte while the system uploads.
//
//   BG3_UPLOADS_ALONG=1  do that. With BG3_AB=uploads:<seconds> in turns with the game's own way
//
// The system begins its uploads with 142dbbc70 and ends them with 142dbc1c0, and so does each group in between. The byte is set to 2 where the
// system itself begins (the game only asks whether it is 0) and is cleared where the system itself ends; both are recognized by where they return to.
#include "uploads_along.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, OUT_AT = 0x354 };
static const uint64_t BEGIN = 0x142dbbc70, END = 0x142dbc1c0;
static const uint32_t begin_is[4] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf3c8e /* stp x14, x15, [x4, #-16]! */, 0xa9bf3083 /* stp x3, x12, [x4, #-16]! */, 0xf81f8c80 /* str x0, [x4, #-8]! */};
static const uint32_t out_is[4] = {0x91006084 /* add x4, x4, #0x18 */, 0xa8c13083 /* ldp x3, x12, [x4], #16 */, 0xa8c13c8e /* ldp x14, x15, [x4], #16 */, 0xf8408490 /* ldr x16, [x4], #8 */};
uint64_t bg3_uploads_begin_on, bg3_uploads_end_on;
uint32_t bg3_uploads_along, bg3_uploads_begun, bg3_uploads_ended; // on just now; how often the byte was set and cleared
static int g_on;
extern char bg3_uploads_begin_hook[], bg3_uploads_end_hook[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define AT(s) "adrp x16, _" s "@PAGE\n add x16, x16, _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define AT(s) "adrp x16, " s "\n add x16, x16, :lo12:" s "\n"
#endif
// x16, x17, x22 and x23 are the translator's own and free here; x4: the game's stack pointer, x21: its fs.
// The record: fs:-0x24bc0 holds an object (made once per thread, then fs:-0x24ba0 is 1) with the pointer to it at 0x18.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_uploads_begin_hook") "\n" SYM("bg3_uploads_begin_hook") ":\n"
        "ldr x22, [x4]\n movz x23, #0x6db7\n movk x23, #0x4220, lsl #16\n movk x23, #1, lsl #32\n cmp x22, x23\n b.ne 1f\n" // back to 142206db7
        AT("bg3_uploads_along") "ldr w17, [x16]\n cbz w17, 1f\n"
        "sub x17, x21, #0x24, lsl #12\n sub x17, x17, #0xba8\n ldrb w22, [x17, #8]\n cbz w22, 1f\n"
        "ldr x17, [x17]\n cbz x17, 1f\n ldrh w22, [x17]\n cbnz w22, 1f\n"  // the first time there is no record yet; and leave a thread that is set to something
        "mov w22, #2\n strb w22, [x17, #1]\n" AT("bg3_uploads_begun") "mov w17, #1\n stadd w17, [x16]\n"
        "1: stp x29, x30, [sp, #-16]!\n stp x14, x15, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n str x0, [x4, #-8]!\n"
        AT("bg3_uploads_begin_on") "ldr x16, [x16]\n br x16\n"
        // x3: the record
        ".globl " SYM("bg3_uploads_end_hook") "\n" SYM("bg3_uploads_end_hook") ":\n"
        "ldrb w17, [x3, #1]\n cmp w17, #2\n b.ne 1f\n"
        "ldr x22, [x4, #0x38]\n movz x23, #0x79a1\n movk x23, #0x4220, lsl #16\n movk x23, #1, lsl #32\n cmp x22, x23\n b.eq 2f\n" // back to 1422079a1
        "movz x23, #0xac3d\n movk x23, #0x4220, lsl #16\n movk x23, #1, lsl #32\n cmp x22, x23\n b.ne 1f\n"                         // or to 14220ac3d
        "2: strb wzr, [x3, #1]\n" AT("bg3_uploads_ended") "mov w17, #1\n stadd w17, [x16]\n"
        "1: " AT("bg3_uploads_end_on") "ldr x17, [x16]\n"
        "add x4, x4, #0x18\n ldp x3, x12, [x4], #16\n ldp x14, x15, [x4], #16\n ldr x16, [x4], #8\n br x17\n"); // x17 is set to 0 next

static uint8_t *place(const Fn *f, uint32_t fns, uint64_t va, uint32_t at, const uint32_t is[4], uint8_t *code, uint64_t code_size) {
    for (uint32_t i = 0; i < fns; i++)
        if (f[i].va == va) return (uint64_t)f[i].off + at + 16 <= code_size && !memcmp(code + f[i].off + at, is, 16) ? code + f[i].off + at : NULL;
    return NULL;
}
static uint64_t jump(uint8_t *at, const char *hook, const uint8_t *code, uint64_t runs_at) { // returns where it goes on
    const uint32_t is[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t to = (uint64_t)(uintptr_t)hook;
    memcpy(at, is, 8), memcpy(at + 8, &to, 8);
    return runs_at + (uint64_t)(at - code) + 16;
}
int bg3_uploads_along_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_UPLOADS_ALONG");
    if (!e || atoi(e) != 1) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint8_t *const begin = place(f, fns, BEGIN, 0, begin_is, code, code_size), *const out = place(f, fns, END, OUT_AT, out_is, code, code_size);
    if (!begin || !out) {
        fprintf(stderr, "[uploads] the functions aren't what was expected; they stay as they were\n");
        return 0;
    }
    bg3_uploads_begin_on = jump(begin, bg3_uploads_begin_hook, code, runs_at);
    bg3_uploads_end_on = jump(out, bg3_uploads_end_hook, code, runs_at);
    g_on = 1, bg3_uploads_along = 1;
    fprintf(stderr, "[uploads] of groups go along with the picture\n");
    return 1;
}
void bg3_uploads_along_frame(void) {
    static uint32_t frame;
    if (!g_on) return;
    __atomic_store_n(&bg3_uploads_along, !bg3_ab_off("uploads"), __ATOMIC_RELAXED);
    if (++frame % 600) return;
    const uint32_t begun = __atomic_exchange_n(&bg3_uploads_begun, 0, __ATOMIC_RELAXED);
    fprintf(stderr, "[uploads] 600 frames: %u times along with the picture, %u ended\n", begun, __atomic_exchange_n(&bg3_uploads_ended, 0, __ATOMIC_RELAXED));
}
