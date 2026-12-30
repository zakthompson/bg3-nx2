// The replaced functions wind the clock of a small picture up for longer, that of a large one or of unknown size as before, and leave it alone when the picture is let go.
#include "../platform/os/os.h"
#include "../runtime/src/keep_icons.c"
#include <assert.h>

static void use(void *fn, uint8_t *picture, uint32_t yes) { // as the game's code calls: the picture in x7, yes in w6, the return address on its own stack at x4
    uint64_t stack[2] = {0x1234, 0};
    register uint8_t *x7 __asm__("x7") = picture;
    register uint32_t w6 __asm__("w6") = yes;
    register uint64_t *x4 __asm__("x4") = stack;
    register uint64_t x16 __asm__("x16");
    register uint32_t w17 __asm__("w17") = 9;
    __asm__ volatile("blr %3" : "+r"(x4), "=r"(x16), "+r"(w17) : "r"(fn), "r"(x7), "r"(w6) : "x22", "x23", "x30", "cc", "memory");
    assert(x16 == 0x1234 && !w17 && x4 == stack + 1);
}

int main(void) {
    enum { SIZE = 0x4000, STEP = 0x40 };
    static uint8_t meta[HEADER + 4 * sizeof(Fn)];
    const Fn f[4] = {{1, 0, 0}, {kind[0].fn, STEP, 0}, {kind[1].fn, 2 * STEP, 0}, {kind[2].fn, 3 * STEP, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    for (int on = 0; on < 2; on++) {
        OsCode code;
        assert(!os_code_alloc(&code, SIZE));
        uint32_t *w = (uint32_t *)(void *)code.rw;
        for (int i = 0; i < SIZE / 4; i++) w[i] = 0xd4200000; // brk
        setenv("BG3_KEEP_ICONS", "600", 1);
        assert(!bg3_keep_icons_code(meta, 4, code.rw, SIZE)); // not these instructions
        for (int k = 0; k < 3; k++) {
            const uint32_t body[9] = {0x6a0600df, 0x54000080, 0x52800016, 0x72a81416, k == 2 ? 0xb90068f6 : 0xb90074f6, 0x390154e6, 0xf8408490, 0x52800011, 0xd65f03c0};
            memcpy(w + (k + 1) * STEP / 4, body, sizeof body);
        }
        const uint32_t first = w[STEP / 4];
        unsetenv("BG3_KEEP_ICONS"), assert(!bg3_keep_icons_code(meta, 4, code.rw, SIZE));
        setenv("BG3_KEEP_ICONS", "5", 1), assert(!bg3_keep_icons_code(meta, 4, code.rw, SIZE) && w[STEP / 4] == first);
        setenv("BG3_KEEP_ICONS", "600", 1);
        if (on) assert(bg3_keep_icons_code(meta, 4, code.rw, 3 * STEP + 32) == 2); // the last one ends too early
        if (on) memcpy(w + STEP / 4, (uint32_t[]){0x6a0600df, 0x54000080, 0x52800016, 0x72a81416}, 16), memcpy(w + 2 * STEP / 4, w + STEP / 4, 16), assert(bg3_keep_icons_code(meta, 4, code.rw, SIZE) == 3);
        assert(!os_code_seal(&code));
        static const struct { uint32_t w, h; int small; } size[] = {{72, 72, 1}, {255, 1, 1}, {1, 255, 1}, {255, 255, 1}, {256, 8, 0}, {8, 256, 0}, {2048, 2048, 0}, {0, 0, 0}, {~0u, ~0u, 0}, {0, 72, 1}};
        for (int k = 0; k < 3; k++) for (size_t i = 0; i < sizeof size / sizeof *size; i++) {
            uint8_t picture[0x80];
            memset(picture, 0x11, sizeof picture);
            memcpy(picture + 0x30, &size[i].w, 4), memcpy(picture + 0x34, &size[i].h, 4);
            uint8_t was[0x80];
            memcpy(was, picture, sizeof was);
            void *fn = (uint8_t *)code.exec + (k + 1) * STEP;
            use(fn, picture, 0), was[0x55] = 0, assert(!memcmp(was, picture, sizeof was));
            use(fn, picture, 1), was[0x55] = 1;
            const float s = on && size[i].small ? 600.0f : 5.0f;
            memcpy(was + kind[k].clock, &s, 4), assert(!memcmp(was, picture, sizeof was));
        }
    }
    puts("ok");
}
