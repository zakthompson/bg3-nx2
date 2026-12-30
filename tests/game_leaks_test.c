// What the game forgets: stand-ins with the instructions around the three places. A wall's count goes from 2 to 1 and no other one is changed; a request
// is given back once, with its number and grid. What the game had set before and does next is as it was.
#include "../platform/os/os.h"
#include "../runtime/src/game_leaks.c"
#include <assert.h>

enum { SIZE = 0xc000, STEP = 0x3000, GIVE = 0x800, LEAD = 13 }; // LEAD: instructions in front of a place
typedef struct { uint64_t x7, x0, x6, x2, x22, x3, x4, x5, x1, sp, x14, x15; } Out;
typedef void (*Run)(void *x14, void *x12, void *x15, Out *out, void *x4);
static uint8_t meta[HEADER + 5 * sizeof(Fn)], *rw;
static uint64_t exec;
static int fit(uint32_t fns, uint64_t size, const char *bits) {
    if (bits) setenv("BG3_GAME_LEAKS", bits, 1); else unsetenv("BG3_GAME_LEAKS");
    return bg3_game_leaks_code(meta, fns, rw, size, exec);
}
static uint8_t *at(int k) { return rw + (k + 1) * STEP + place[k].at; }
static int same(void) { // nothing has been changed
    for (int k = 0; k < PLACES; k++) if (memcmp(at(k), place[k].there, 20)) return 0;
    return 1;
}
int main(void) {
    const Fn f[5] = {{1, 0, 0}, {GIVE_BACK, GIVE, 0}, {place[0].fn, STEP, 0}, {place[1].fn, 2 * STEP, 0}, {place[2].fn, 3 * STEP, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    // Called as C would: the arguments into the game's registers, over the place, and out again. The three behind it show which place was gone back to, and the flags
    static const uint32_t before[LEAD] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf5ff6 /* stp x22, x23, [sp, #-16]! */, 0xa9bf73fb /* stp x27, x28, [sp, #-16]! */, 0xa9bf53f3 /* stp x19, x20, [sp, #-16]! */,
                                         0xaa0303f3 /* mov x19, x3: out */, 0xaa0003ee /* mov x14, x0 */, 0xaa0103ec /* mov x12, x1 */, 0xaa0203ef /* mov x15, x2 */, 0xd2800063 /* mov x3, #3 */, 0xd28000a5 /* mov x5, #5 */,
                                         0x910003fd /* mov x29, sp */, 0xd503201f, 0xd503201f};
    static const uint32_t after[] = {0xa9000267 /* stp x7, x0, [x19] */, 0xa9010a66 /* stp x6, x2, [x19, #16] */, 0xa9020e76 /* stp x22, x3, [x19, #32] */, 0xa9031664 /* stp x4, x5, [x19, #48] */, 0x910003f0 /* mov x16, sp */,
                                     0xcb1d0210 /* sub x16, x16, x29 */, 0xa9044261 /* stp x1, x16, [x19, #64] */, 0xa9053e6e /* stp x14, x15, [x19, #80] */, 0xa8c153f3, 0xa8c173fb, 0xa8c15ff6, 0xa8c17bfd /* and back */, 0xd65f03c0 /* ret */};
    // The function that takes requests back: size of the table 0: at once to its end. The stand-in counts itself at the grid: [grid] = number, [grid + 8] += 1, [grid + 16] = its stack
    static const uint32_t give[] = {0xb90000e6 /* str w6, [x7] */, 0xf94004e0 /* ldr x0, [x7, #8] */, 0x91000400 /* add x0, x0, #1 */, 0xf90004e0 /* str x0, [x7, #8] */, 0xf90008e4 /* str x4, [x7, #16] */, 0x92800000 /* mov x0, #-1 */, 0xaa0003e1, 0xaa0003e2,
                                    0xaa0003e6, 0xaa0003e7 /* what a call may change */, 0xaa0003ef /* x15 is changed below by the place itself */, 0xa8c17bfd, 0xf8408490 /* ldr x16, [x4], #8 */, 0x52800011 /* mov w17, #0 */, 0xd65f03c0};
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    rw = code.rw, exec = (uint64_t)(uintptr_t)code.exec;
    for (int i = 0; i < SIZE / 4; i++) ((uint32_t *)(void *)rw)[i] = 0xd4200000; // brk
    assert(!fit(5, SIZE, "3")); // not these instructions
    for (int k = 0; k < PLACES; k++) {
        memcpy(at(k) - 4 * LEAD, before, sizeof before), memcpy(at(k), place[k].there, 20);
        if (k == 0) assert(!fit(5, SIZE, "1") && !memcmp(at(0), place[0].there, 20)); // only one of the two
        if (k == 2) assert(!fit(5, SIZE, "2") && same()); // the function to call isn't what is expected
    }
    memcpy(rw + GIVE, give_back, sizeof give_back);
    assert(!fit(4, SIZE, "2") && !fit(3, SIZE, "1") && !fit(5, STEP * 3 + place[2].at + 16, "2") && !fit(5, SIZE, NULL) && !fit(5, SIZE, "0") && same()); // no such function; it ends too early; off
    assert(fit(5, SIZE, "1") == 2 && !memcmp(at(2), place[2].there, 20) && fit(5, SIZE, "2") == 1);
    assert(!fit(5, SIZE, "3")); // not twice
    // Now behind each place what tells: its number in x1, and for the third the flags
    for (int k = 0; k < PLACES; k++) {
        uint32_t *w = (uint32_t *)(void *)(at(k) + 16);
        if (k < WALLS) w++; // ldr x22, [x0, #0x58] stays
        *w++ = 0xd2800021u + ((uint32_t)k << 5); // mov x1, #1 + k
        if (k == 2) *w++ = 0x9a9f17e0; // cset x0, eq
        memcpy(w, after, sizeof after);
    }
    static const uint32_t tst = 0x54000920; // b.eq to the end: put the stand-in behind the four instructions, reached with a table that isn't empty
    assert(give_back[3] == tst), memcpy(rw + GIVE + 16, give, sizeof give);
    assert(!os_code_seal(&code));
    uint64_t stack[256];
    for (int k = 0; k < WALLS; k++) for (uint32_t count = 0; count < 6; count++) for (int none = 0; none < 2; none++) {
        uint64_t table[12] = {[11] = 0xadd}, scene[1] = {(uint64_t)(uintptr_t)table}, maker[3] = {7, 8, (uint64_t)(uintptr_t)scene}, body = 9;
        uint32_t shape[12];
        for (uint32_t i = 0; i < 12; i++) shape[i] = 0x100 + i;
        shape[8] = count; // +0x20
        Out o = {0};
        ((Run)(uintptr_t)(exec + (uint64_t)(k + 1) * STEP + place[k].at - 4 * LEAD))(maker, none ? NULL : shape, &body, &o, stack);
        for (uint32_t i = 0; i < 12; i++) assert(shape[i] == (i != 8 ? 0x100 + i : count == 2 && !none ? 1 : count));
        assert(o.x7 == (uint64_t)(uintptr_t)scene && o.x0 == (uint64_t)(uintptr_t)table && o.x6 == (uint64_t)(uintptr_t)&body && !o.x2 && o.x22 == 0xadd && o.x3 == 3 && o.x5 == 5 && o.x1 == (uint64_t)k + 1 && !o.sp);
    }
    static const int32_t number[] = {0, 1, 4711, -1337, -1, -1338, 0x7fffffff};
    for (unsigned i = 0; i < sizeof number / 4; i++) for (int grid_there = 0; grid_there < 2; grid_there++) for (uint32_t list = 0; list < 2; list++) {
        uint64_t grid[40] = {99, 0, 0};
        grid[0xf0 / 8] = 5ull << 32; // size of its table
        memset(stack, 0x55, sizeof stack);
        stack[0x20 / 8] = grid_there ? (uint64_t)(uintptr_t)grid : 0, stack[0x1d8 / 8] = 0xffffffff00000000ull | list;
        Out o = {0};
        ((Run)(uintptr_t)(exec + 3 * STEP + place[2].at - 4 * LEAD))((void *)14, (void *)12, (void *)(uintptr_t)(0xabc00000000ull | (uint32_t)number[i]), &o, stack);
        const int asked = grid_there && number[i] != -1337;
        assert(grid[1] == (uint64_t)asked && (uint32_t)grid[0] == (asked ? (uint32_t)number[i] : 99));
        assert(!asked || grid[2] == (uint64_t)(uintptr_t)stack - 8); // the game's stack: even before the return address
        assert(o.x4 == (uint64_t)(uintptr_t)stack && !stack[0x208 / 8] && o.x15 == stack[0x20 / 8] && o.x22 == list && o.x0 == !list && o.x1 == 3 && o.x3 == 3 && o.x5 == 5 && o.x14 == 14 && !o.sp);
    }
    puts("ok");
}
