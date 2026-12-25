// Compares bg3_move_code with the truth: a second image, translated with all bases (bg3_aot.rs, bg3_link.rs, PAD_BASE in nxi.rs)
// 4 GiB higher. Needs the game, so it isn't part of the test suite; run it after a change of the game or the translator.
//   clang -O2 tests/move_code_check.c -o check && check bg3.nxi moved.nxi
//
// Most functions are the same instruction for instruction and are compared like that, without the branches to other functions. The
// second code generator arranges some of its functions differently, and has places in the table of functions in them; of those the
// addresses are compared, in any order.
#include "../runtime/src/move_code.c"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>

typedef struct { char magic[8]; uint32_t version, code_version, helpers, fns, relocs, imports; uint64_t code_offset, code_size, span, pads; } Header;
static uint8_t *map(const char *path) {
    int fd = open(path, O_RDONLY);
    struct stat s;
    if (fd < 0 || fstat(fd, &s)) return NULL;
    void *p = mmap(NULL, (size_t)s.st_size, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    return p == MAP_FAILED ? NULL : p;
}
static int by_off(const void *a, const void *b) { return (((const Fn *)a)->off > ((const Fn *)b)->off) - (((const Fn *)a)->off < ((const Fn *)b)->off); }
static int by_value(const void *a, const void *b) { return (*(const uint64_t *)a > *(const uint64_t *)b) - (*(const uint64_t *)a < *(const uint64_t *)b); }
// All constants whose upper half is 2, sorted; one with unknown lower half is ~0.
static size_t constants(const uint32_t *w, uint32_t from, uint32_t to, uint64_t *out) {
    size_t n = 0;
    for (uint32_t i = from + 1; i < to; i++) {
        uint32_t half = 0;
        if (w[i] == 2 && i & 1) out[n++] = 2ull << 32 | w[i - 1];
        else if ((w[i] & 0xffffffe0) == 0xf2c00040) out[n++] = lower_half(w, i, &half) ? 2ull << 32 | half : ~0ull;
    }
    qsort(out, n, 8, by_value);
    return n;
}
int main(int c, char **v) {
    uint8_t *a = c > 2 ? map(v[1]) : NULL, *b = c > 2 ? map(v[2]) : NULL;
    if (!a || !b) return 2;
    const Header *h = (const Header *)a, *g = (const Header *)b;
    if (h->fns != g->fns || h->span != g->span) return puts("not the same game"), 1;
    const MoveImage image[] = {{0x140000000, h->span}, {0x150000000, 2 << 20}, {0x158000000, 0x80000}};
    uint32_t *x = (uint32_t *)(a + h->code_offset), *y = (uint32_t *)(b + g->code_offset);
    Fn *f = malloc((h->fns + 1) * sizeof *f), *e = malloc((h->fns + 1) * sizeof *e);
    memcpy(f, a + sizeof *h, h->fns * sizeof *f), memcpy(e, b + sizeof *g, h->fns * sizeof *e);
    clock_t t = clock();
    MoveCount n = bg3_move_code(f, h->fns, a + h->code_offset, h->code_size, image, 3, 1ull << 32);
    printf("%u literals, %u pairs, %u others, %u numbers left, %u with unknown lower half; %.0f ms\n", n.literals, n.pairs, n.others, n.left, n.lost, (double)(clock() - t) * 1e3 / CLOCKS_PER_SEC);
    qsort(f, h->fns, sizeof *f, by_off), qsort(e, h->fns, sizeof *e, by_off);
    f[h->fns].off = (uint32_t)h->code_size, e[h->fns].off = (uint32_t)g->code_size;
    uint32_t exact = 0, loose = 0, bad = 0;
    uint64_t *p = malloc(8 << 20), *q = malloc(8 << 20);
    for (uint32_t i = 0; i < h->fns; i++) {
        if (f[i].va + (1ull << 32) != e[i].va || f[i].tag != e[i].tag) return puts("the functions are in another order"), 1;
        uint32_t from = f[i].off / 4, to = f[i + 1].off / 4, at = e[i].off / 4, end = e[i + 1].off / 4, k = 0;
        if (!(f[i].tag & 2)) { // up to its end or the island behind it
            while (from + k < to && at + k < end && (x[from + k] == y[at + k] || ((x[from + k] & 0x7c000000) == 0x14000000 && (y[at + k] & 0x7c000000) == 0x14000000))) k++;
            if (from + k == to || to - from != end - at) exact++;
            else if (bad++ < 40) printf("0x%llx + 0x%x: %08x, but should be %08x\n", (unsigned long long)f[i].va, k * 4, x[from + k], y[at + k]);
            if (to - from != end - at) printf("0x%llx: compared up to 0x%x, before an island\n", (unsigned long long)f[i].va, k * 4);
            continue;
        }
        size_t np = constants(x, from, to, p), nq = constants(y, at, end, q), d = 0;
        while (d < np && d < nq && p[d] == q[d]) d++;
        if (d == np && d == nq) loose++;
        else if (bad++ < 40) printf("0x%llx (other generator): %zu addresses, should be %zu; first difference 0x%llx, 0x%llx\n", (unsigned long long)f[i].va, np, nq, (unsigned long long)(d < np ? p[d] : 0), (unsigned long long)(d < nq ? q[d] : 0));
    }
    printf("%u functions the same, %u with the same addresses, %u wrong\n", exact, loose, bad);
    return bad != 0;
}
