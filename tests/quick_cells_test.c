// Searching a cell's list: a stand-in with the instructions of the game's loop gives the same place as the replaced one, for every length and place.
#include "../platform/os/os.h"
#include "../runtime/src/quick_cells.c"
#include <assert.h>

typedef uint64_t (*Search)(const uint64_t *, uint64_t, uint64_t); // the place, ~0: nowhere
int main(void) {
    enum { SIZE = 0x4000, FROM = 0x100, MOST = 70 };
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{1, 0, 0}, {MOVE, FROM, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    // Called as C would: x14 is the entry to find, the result in x0; x22, x23, x27 and x28 are C's, but free to use in the game's code. The way for one that isn't there leads to its place in the game's function, 0x2f58.
    static const uint32_t start[] = {0xaa0203ee /* mov x14, x2 */, 0xa9bd7bfd /* stp x29, x30, [sp, #-48]! */, 0xa9015ff6 /* stp x22, x23, [sp, #16] */, 0xa90273fb /* stp x27, x28, [sp, #32] */},
        loop[] = {0x52800006, 0x8b060c1c, 0x53000b9b, 0x3504043b, 0xc8dfff96, 0xeb0e02df, 0x540000a0, 0x910004c6, 0xeb06003f, 0x54ffff01, 0x1400027b},
        end[] = {0xaa0603e0 /* mov x0, x6 */, 0xa9415ff6, 0xa94273fb, 0xa8c37bfd /* and back */, 0xd65f03c0 /* ret */}, nowhere[] = {0x92800006 /* mov x6, #-1 */, 0x17fffd85 /* b, found */};
    Search search[2];
    for (int k = 0; k < 2; k++) {
        OsCode code;
        assert(!os_code_alloc(&code, SIZE));
        uint32_t *w = (uint32_t *)(void *)((uint8_t *)code.rw + FROM);
        for (int i = 0; i < 0xc00; i++) w[i] = 0xd4200000; // brk
        memcpy(w + SEARCH / 4 - 5, start, sizeof start);
        memcpy(w + FOUND / 4, end, sizeof end), memcpy(w + 0x2f58 / 4, nowhere, sizeof nowhere);
        if (k) unsetenv("BG3_QUICK_CELLS"), assert(!bg3_quick_cells_code(meta, 2, code.rw, SIZE)), setenv("BG3_QUICK_CELLS", "1", 1);
        if (k) assert(!bg3_quick_cells_code(meta, 2, code.rw, SIZE) && w[SEARCH / 4] == 0xd4200000); // not these instructions
        memcpy(w + SEARCH / 4 - 1, loop, sizeof loop);
        if (k) assert(!bg3_quick_cells_code(meta, 1, code.rw, SIZE) && !bg3_quick_cells_code(meta, 2, code.rw, FROM + FOUND - 4)); // no such function; it ends too early
        if (k) assert(bg3_quick_cells_code(meta, 2, code.rw, SIZE) == 1 && w[SEARCH / 4] == 0x580000b0 && w[SEARCH / 4 - 1] == 0x52800006 && w[AFTER / 4] == 0x1400027b);
        assert(!os_code_seal(&code));
        search[k] = (Search)((uintptr_t)code.exec + FROM + SEARCH - 20);
    }
    static uint64_t list[MOST + 9];
    int n = 0;
    for (int size = 1; size <= MOST; size++) for (int at = 0; at <= size; at++, n++) { // at == size: it stands only behind the end
        for (int i = 0; i < MOST + 9; i++) list[i] = 0x1234500000000000ull + (uint64_t)i * 0x100000001ull;
        const uint64_t which = 0xabcdef0012345678ull;
        list[at] = which, list[at + 1 + n % 8] = which; // and once more: the first counts
        const uint64_t was = search[0](list, (uint64_t)size, which), is = search[1](list, (uint64_t)size, which);
        assert(was == is && was == (at < size ? (uint64_t)at : ~0ull));
        list[at] ^= 1ull << (n % 64), list[at + 1 + n % 8] = 0; // nearly the same is another one
        assert(search[0](list, (uint64_t)size, which) == ~0ull && search[1](list, (uint64_t)size, which) == ~0ull);
    }
    printf("ok, %d lists\n", n);
}
