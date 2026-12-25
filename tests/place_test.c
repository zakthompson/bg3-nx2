// platform/os/place.c, with regions placed at random as the console's kernel does it. Also says how often the usual place is taken.
#include "../platform/os/place.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define GIB (1ull << 30)
static uint64_t g_code, g_code_size; // the program itself
static int is_free(uint64_t at, uint64_t size) { return at + size <= g_code || at >= g_code + g_code_size; }
static uint64_t below(uint64_t n) { return n ? ((uint64_t)arc4random() << 32 | arc4random()) % n : 0; }

int main(void) {
    const uint64_t begin = 0x8000000, end = 0x8000000000, at = 0x140000000, size = 0x18100000, unit = 2 << 20;
    int taken = 0, rounds = 200000;
    for (int n = 0; n < rounds; n++) {
        // Sizes as measured on the console (alias, heap); those of the last two are the ones of the first Switch.
        PlaceRegion r[4] = {{0, 128 * GIB}, {0, 12 * GIB}, {0, 2 * GIB}, {0, 64 * GIB}};
        uint64_t need = 0, offset[4];
        for (int i = 0; i < 4; i++) need += r[i].size;
        g_code_size = 32 << 20, g_code = begin + below((end - begin - g_code_size) / unit) * unit;
        // All go before the program or all behind it, wherever there is more room, in a random order with random gaps.
        const int before = g_code - begin >= end - (g_code + g_code_size);
        const uint64_t from = before ? begin : g_code + g_code_size, room = before ? g_code - begin : end - from;
        if (room < need) continue;
        for (int i = 0; i < 4; i++) offset[i] = below((room - need) / unit + 1) * unit;
        for (int i = 0; i < 4; i++) {
            r[i].at = from + offset[i];
            for (int k = 0; k < 4; k++) if (offset[k] < offset[i] || (offset[k] == offset[i] && k < i)) r[i].at += r[k].size;
            assert(r[i].at + r[i].size <= end);
        }
        const uint64_t got = place_find(at, size, end, r, 4, is_free);
        assert(got && (got - at) % PLACE_STEP == 0 && got + size <= end && is_free(got, size));
        for (int i = 0; i < 4; i++) assert(got + size <= r[i].at || got >= r[i].at + r[i].size);
        taken += got != at;
    }
    const PlaceRegion all = {0, end};
    assert(!place_find(at, size, end, &all, 1, is_free));
    printf("ok; always found one; the usual one was taken in %.1f%% of the starts\n", 100.0 * taken / rounds);
}
