// Two places where the game forgets to give something back, so that it takes more and more memory for as long as one walks about: 11 MB a minute on
// the console (log 613), and Act 3 has only about 300 MB left. Both are the game's own and happen without any of our changes, too.
//
//   BG3_GAME_LEAKS=<bits>
//   1  Walls. When it looks for a way on foot, the game puts thin upright boxes along the edges of the ground's cells into a small PhysX scene of
//      their own, and round ones the same way. For each it makes a shape and a body, and gives the shape to the body. PhysX counts who holds a shape:
//      that is now the body and the maker. The maker should let go of it (PxShape::release), but doesn't, so when the scene is thrown away with its
//      bodies, the shape stays for ever, 272 bytes and a place in PhysX's list of all shapes; 340 a second at the Last Light Inn. Here the count goes
//      from 2 to 1 once the body has it, which is all that release does there. The shape then goes with its body.
//   2  Ways. While a figure is steered with the stick, the game asks the ground's grid for a way to a point just ahead, up to 18 times a second, takes
//      one number from the answer and forgets the request's number. The request stays in the grid's table, 3.5 KB each. Here it is given
//      back with the function that the game uses for it everywhere else.
#include "game_leaks.h"
#include "keep.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, WALLS = 2, PLACES = 3 };
extern char bg3_leak_0[], bg3_leak_1[], bg3_leak_2[];
__attribute__((used)) uint64_t bg3_leak_back_0, bg3_leak_back_1, bg3_leak_back_2, bg3_leak_give_back;
#define GIVE_BACK 0x142810bd0ull // (the grid, the request's number)
static const uint32_t give_back[4] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xb940f4e1 /* ldr w1, [x7, #0xf4]: size of the table */, 0xea01003f /* tst x1, x1 */, 0x54000920 /* b.eq, to its end */};
static const struct { uint64_t fn; uint32_t at; char *to; uint64_t *back; uint32_t there[5]; } place[PLACES] = {
    // Right after PxRigidActor::attachShape; then the body goes into the scene (PxScene::addActor)
    {0x143a42e20, 0x14c, bg3_leak_0, &bg3_leak_back_0, {0xf94009c7 /* ldr x7, [x14, #0x10] */, 0xf94000e0 /* ldr x0, [x7] */, 0xaa0f03e6 /* mov x6, x15 */, 0x52800002 /* mov w2, #0 */, 0xf9402c16 /* ldr x22, [x0, #0x58] */}},
    {0x143a43060, 0x15c, bg3_leak_1, &bg3_leak_back_1, {0xf94009c7, 0xf94000e0, 0xaa0f03e6, 0x52800002, 0xf9402c16}},
    // The answer has been looked at; the grid comes into the register that held the request's number
    {0x142c72e00, 0x27ec, bg3_leak_2, &bg3_leak_back_2, {0xf901049f /* str xzr, [x4, #0x208] */, 0xf940108f /* ldr x15, [x4, #0x20] */, 0xb941d896 /* ldr w22, [x4, #0x1d8] */, 0x710002df /* cmp w22, #0 */, 0x54003b21 /* b.ne */}},
};
// x12 the shape, or 0, its count at +0x20; x14 the maker, x15 the body. x16, x17, x22 and x23 are the translator's own. Other counts than 2 are left alone.
#define LET_GO(n)                                                                                                                  \
    ".globl " SYM("bg3_leak_" n) "\n.p2align 4\n" SYM("bg3_leak_" n) ":\n cbz x12, 3f\n add x22, x12, #0x20\n"                     \
    "1: ldaxr w16, [x22]\n cmp w16, #2\n b.ne 2f\n mov w16, #1\n stlxr w17, w16, [x22]\n cbnz w17, 1b\n b 3f\n2: clrex\n"          \
    "3: ldr x7, [x14, #0x10]\n ldr x0, [x7]\n mov x6, x15\n mov w2, #0\n" LOAD("x16", "bg3_leak_back_" n) "br x16\n"
// w15 the request's number, -1337 for none. x4 is the game's stack, on it the grid. What a call may change isn't needed any more here: one of the two ways
// to this place comes from a call. A function of the game takes its return address from the game's stack, but goes back by x30.
__asm__(".text\n" LET_GO("0") LET_GO("1")
        ".globl " SYM("bg3_leak_2") "\n.p2align 4\n" SYM("bg3_leak_2") ":\n str xzr, [x4, #0x208]\n ldr x7, [x4, #0x20]\n cmn w15, #1337\n b.eq 1f\n cbz x7, 1f\n"
        "mov w6, w15\n str x30, [sp, #-16]!\n str xzr, [x4, #-8]!\n" LOAD("x16", "bg3_leak_give_back") "blr x16\n ldr x30, [sp], #16\n"
        "1: ldr x15, [x4, #0x20]\n ldr w22, [x4, #0x1d8]\n" LOAD("x16", "bg3_leak_back_2") "cmp w22, #0\n br x16\n");

static const Fn *find(const Fn *f, uint32_t fns, uint64_t va) {
    for (uint32_t i = 0; i < fns; i++) if (f[i].va == va) return f + i;
    return NULL;
}
int bg3_game_leaks_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t exec) {
    const char *e = getenv("BG3_GAME_LEAKS");
    const int bits = e ? atoi(e) : 0;
    const Fn *all = (const Fn *)(meta + HEADER), *f[PLACES], *give = find(all, fns, GIVE_BACK);
    int done = 0;
    for (int part = 0; part < 2; part++) { // each entirely or not at all
        const int from = part ? WALLS : 0, to = part ? PLACES : WALLS;
        if (!(bits >> part & 1)) continue;
        int fits = !part || (give && (uint64_t)give->off + sizeof give_back <= code_size && !memcmp(code + give->off, give_back, sizeof give_back));
        for (int k = from; k < to; k++) {
            f[k] = find(all, fns, place[k].fn);
            fits &= f[k] && (uint64_t)f[k]->off + place[k].at + sizeof place[k].there <= code_size && !memcmp(code + f[k]->off + place[k].at, place[k].there, sizeof place[k].there);
        }
        if (!fits) {
            fprintf(stderr, "[leaks] part %d of the code isn't what was expected; it stays as it was\n", part + 1);
            continue;
        }
        if (part) bg3_leak_give_back = exec + give->off;
        for (int k = from; k < to; k++, done++) {
            static const uint32_t jump[2] = {0x58000050 /* ldr x16, 8 bytes on */, 0xd61f0200 /* br x16 */};
            uint8_t *const c = code + f[k]->off + place[k].at;
            const uint64_t target = (uint64_t)(uintptr_t)place[k].to;
            *place[k].back = exec + f[k]->off + place[k].at + 16;
            memcpy(c, jump, 8), memcpy(c + 8, &target, 8);
        }
    }
    return done;
}
