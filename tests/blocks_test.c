// Random blocks, checked for alignment, overlap and what is given back.
#include "../platform/os/blocks.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { N = 60 };
static struct { uintptr_t at; size_t size; } a[N];
static void run(size_t reserved) {
    size_t most = 0, taken = 0;
    assert(!reserved || !blocks_reserve(reserved));
    for (int round = 0; round < 200000; round++) {
        int i = rand() % N;
        if (a[i].size) {
            blocks_free((void *)a[i].at, a[i].size);
            a[i].size = 0;
        } else {
            size_t align = (size_t)0x1000 << rand() % 14, size = (size_t)(1 + rand() % (rand() % 8 ? 0x500000 : 0x14000000));
            uintptr_t p = (uintptr_t)blocks_alloc(size, align);
            assert(p && p % align == 0 && p % BLOCKS_STEP == 0);
            for (int k = 0; k < N; k++) assert(!a[k].size || p + size <= a[k].at || a[k].at + a[k].size <= p);
            *(volatile char *)p = 1, *(volatile char *)(p + size - 1) = 1;
            a[i].at = p, a[i].size = size;
        }
        size_t now = 0;
        for (int k = 0; k < N; k++) now += a[k].size;
        assert(blocks_taken() - blocks_unused() >= now);
        if (reserved) assert(blocks_taken() - blocks_unused() < now + N * BLOCKS_STEP);
        if (now > most) most = now, taken = blocks_taken();
    }
    for (int i = 0; i < N; i++) if (a[i].size) blocks_free((void *)a[i].at, a[i].size), a[i].size = 0;
    assert(blocks_taken() == 0);
    assert(blocks_unused() == 0);
    printf("ok; at the most %zu MiB in use of %zu MiB taken\n", most >> 20, taken >> 20);
}
int main(void) {
    srand(1);
    run(0);
    run((size_t)6 << 30);
    // Large ones come from the end and small ones from the beginning, so what is freed in the middle fits together again.
    assert(!blocks_reserve(1 << 30));
    void *large = blocks_alloc(100 << 20, BLOCKS_STEP), *small = blocks_alloc(2 << 20, 2 << 20), *next = blocks_alloc(100 << 20, BLOCKS_STEP);
    assert((char *)next + (100 << 20) == (char *)large && small < next);
    blocks_free(small, 2 << 20);
    assert(blocks_unused() == ((size_t)1024 - 200) << 20 && blocks_largest() == blocks_unused());
    void *middle = blocks_alloc(1 << 20, BLOCKS_STEP); // from the beginning, so the rest stays in one piece
    assert(blocks_largest() == ((size_t)1024 - 201) << 20);
    blocks_free(middle, 1 << 20);
    void *most = blocks_alloc((1024 - 200) << 20, BLOCKS_STEP);
    assert(most && (char *)most + ((1024 - 200) << 20) == (char *)next && !blocks_unused());
    puts("ok; one region is filled from both ends");
}
