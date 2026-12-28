// The hook where the game packs the picture of a save: a stand-in with the same first instructions that says what it was given.
#include "../platform/os/os.h"
#include "../runtime/src/save_picture.c"
#include <assert.h>

// Goes on 16 bytes in, with the frame already on the stack. Changes everything it may change, and keeps what x86 keeps.
extern char stand_in[], stand_in_end[], other_way[], other_way_end[];
__asm__(".text\n.p2align 2\n.globl " SYM("stand_in") "\n" SYM("stand_in") ":\n"
        "stp x2, x4, [x7]\n str x1, [x7, #16]\n ldr x0, [x2]\n add x16, x2, x1\n ldurb w16, [x16, #-1]\n str x16, [x7, #24]\n"
        "fmov d0, #1.5\n mov v0.d[1], x1\n mov x1, #101\n mov x2, #102\n mov x6, #106\n mov x7, #107\n mov x8, #108\n mov x9, #109\n mov x10, #110\n mov x11, #111\n"
        "ldr x16, [x4], #8\n mov w17, #0\n ldp x29, x30, [sp], #16\n ret\n"
        ".globl " SYM("stand_in_end") "\n" SYM("stand_in_end") ":\n"
        ".globl " SYM("other_way") "\n" SYM("other_way") ":\n mov x0, #77\n ldr x16, [x4], #8\n mov w17, #0\n ldp x29, x30, [sp], #16\n ret\n"
        ".globl " SYM("other_way_end") "\n" SYM("other_way_end") ":\n");

static uint64_t g_stack[16], g_code, g_seen[4];
static double g_float;
static uint64_t pack(const uint8_t *pixels, uint64_t size, uint32_t kind) {
    static uint32_t what[16];
    what[6] = kind; // +24
    memset(g_seen, 0, sizeof g_seen);
    g_stack[10] = 0x140001234; // where the game goes back to
    register uint64_t x0 __asm__("x0") = 0, x1 __asm__("x1") = size, x2 __asm__("x2") = (uint64_t)(uintptr_t)pixels, x3 __asm__("x3") = 3, x4 __asm__("x4") = (uint64_t)(uintptr_t)(g_stack + 10);
    register uint64_t x5 __asm__("x5") = 5, x6 __asm__("x6") = (uint64_t)(uintptr_t)what, x7 __asm__("x7") = (uint64_t)(uintptr_t)g_seen, x9 __asm__("x9") = g_code, x16 __asm__("x16"), x17 __asm__("x17") = 9;
    register uint64_t x12 __asm__("x12") = 12, x13 __asm__("x13") = 13, x14 __asm__("x14") = 14, x15 __asm__("x15") = 15;
    register double d0 __asm__("d0") = 0;
    __asm__ volatile("blr x9" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7), "+r"(x9), "+r"(x12), "+r"(x13), "+r"(x14), "+r"(x15), "=r"(x16), "+r"(x17), "+w"(d0)
                     :: "x8", "x10", "x11", "x22", "x30", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31", "cc", "memory");
    const uint64_t got = x0, at = x4, second = x2, back = x16, how = x17;
    g_float = d0;
    assert(x3 == 3 && x5 == 5 && x12 == 12 && x13 == 13 && x14 == 14 && x15 == 15);
    assert(at == (uint64_t)(uintptr_t)(g_stack + 11) && back == 0x140001234 && !how); // the function has taken its return address itself, once
    assert(kind > 1 || second == 102);
    return got;
}
int main(void) {
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{0x140001000, 0, 0}, {PACK, 0x40, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    OsCode code;
    assert(!os_code_alloc(&code, 0x4000));
    uint8_t *w = (uint8_t *)code.rw + 0x40;
    const uint64_t at = (uint64_t)(uintptr_t)code.exec;
    assert((size_t)(stand_in_end - stand_in) < ELSEWHERE - 16);
    memcpy(w, is, sizeof is), memcpy(w + 16, stand_in, (size_t)(stand_in_end - stand_in)), memcpy(w + ELSEWHERE, other_way, (size_t)(other_way_end - other_way));
    assert(!bg3_save_picture_code(meta, 2, code.rw, 0x4000, at) && !memcmp(w, is, 16)); // nobody asked for it
    setenv("BG3_SAVE_PICTURE", "1", 1);
    w[12] ^= 0x20;
    assert(!bg3_save_picture_code(meta, 2, code.rw, 0x4000, at)); // another branch: not what was expected
    w[12] ^= 0x20;
    assert(!bg3_save_picture_code(meta, 1, code.rw, 0x4000, at) && !memcmp(w, is, 16)); // the function isn't there
    assert(bg3_save_picture_code(meta, 2, code.rw, 0x4000, at) && memcmp(w, is, 16));
    assert(!os_code_seal(&code));
    g_code = at + 0x40;

    enum { SIZE = 1280 * 720 * 4 };
    uint8_t *pixels = malloc(SIZE);
    for (int i = 0; i < SIZE; i++) pixels[i] = (uint8_t)(i * 7 + i / 251);
    uint64_t first;
    memcpy(&first, pixels, 8);
    for (int i = 0; i < 3; i++) {
        assert(pack(pixels, SIZE, 1) == first && g_float == 1.5);
        assert(g_seen[0] && g_seen[0] != (uint64_t)(uintptr_t)pixels); // it was given the copy
        assert(g_seen[1] == (uint64_t)(uintptr_t)(g_stack + 10) && g_seen[2] == SIZE && g_seen[3] == pixels[SIZE - 1]); // with the stack as it was, and all of it
    }
    assert(pack(pixels, SIZE, 2) == 77 && !g_seen[0]); // the kinds of pictures it doesn't take
    assert(pack(pixels, (64ull << 20) + 1, 2) == 77);
    assert(!bg3_save_picture_copy(pixels, (64ull << 20) + 1) && !bg3_save_picture_copy(NULL, 8) && !bg3_save_picture_copy(pixels, 0)); // then the picture itself is used
    free(pixels);
    puts("ok");
}
