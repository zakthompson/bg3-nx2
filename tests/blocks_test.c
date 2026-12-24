// Random blocks, checked for alignment, overlap and what is given back.
#include "../platform/os/blocks.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { N = 60 };
static struct { uintptr_t at; size_t size; } a[N];
int main(void) {
    srand(1);
    size_t most = 0, taken = 0;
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
        assert(blocks_taken() >= now);
        if (now > most) most = now, taken = blocks_taken();
    }
    for (int i = 0; i < N; i++) if (a[i].size) blocks_free((void *)a[i].at, a[i].size);
    assert(blocks_taken() == 0);
    printf("ok; at the most %zu MiB in use of %zu MiB taken\n", most >> 20, taken >> 20);
}
