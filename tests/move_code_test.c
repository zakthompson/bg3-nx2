// runtime/src/move_code.c on a few instructions: all forms of an address, and what only looks like one.
#include "../runtime/src/move_code.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    const Fn fn[] = {{0x140001000, 0, 0}, {0x14647aa80, 32 * 4, 0}};
    const MoveImage image[] = {{0x140000000, 0x8000000}, {0x158000000, 0x80000}};
    static uint32_t w[64], was[64];
    w[0] = 0xd2a82e40, w[1] = 0xf2c00020;                                        // x0 = 0x141720000
    w[2] = 0xd2a82e40, w[3] = 0xf2c00021;                                        // not the same register: nothing below x1
    w[4] = 0xd2ac0004, w[5] = 0xf2c00024;                                        // x4 = 0x160000000, behind the game
    w[6] = 0xd2926a01, w[7] = 0xaa0103ea, w[8] = 0xf2a8584a, w[9] = 0xf90023ea;  // x1; x10 = x1; movk x10; str x10, [sp, 64]
    w[10] = 0xd280000a, w[11] = 0xf94023ef, w[12] = 0xf2c0002f;                  // x10 = 0; ldr x15, [sp, 64]; movk x15
    w[14] = 0x58000010, w[15] = 1;                                               // 8 bytes: 0x158000010
    w[16] = 0x40000000, w[17] = 1, w[18] = 0x48000001, w[19] = 1;                // the start; just behind the end
    w[20] = 0x40001000, w[21] = 2;                                               // something else on top
    w[32] = 0xd2a85900, w[33] = 0xf2c00020;                                      // 0x142c80000: here a number
    w[36] = 0x42c80010, w[37] = 1;                                               // and here an address
    memcpy(was, w, sizeof w);
    const MoveCount n = bg3_move_code(fn, 2, (uint8_t *)w, sizeof w, image, 2, 0x6f00000000);
    was[1] = 0xf2c00000 | 0x70 << 5, was[12] = 0xf2c0000f | 0x70 << 5, was[15] = was[17] = was[37] = 0x70;
    assert(!memcmp(was, w, sizeof w));
    assert(n.literals == 3 && n.pairs == 1 && n.others == 1 && n.left == 1 && n.lost == 1);
    puts("ok");
}
