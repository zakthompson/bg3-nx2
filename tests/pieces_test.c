// Ranges of addresses that get memory in pieces. Without memory they can't be touched here, so a mistake crashes the test.
#include "../platform/os/pieces.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

enum { M = 1 << 20 };
static size_t g_left = 512; // pieces of memory there are
static int back(void *at, size_t size) {
    if (!__atomic_load_n(&g_left, __ATOMIC_RELAXED)) return -1;
    __atomic_fetch_sub(&g_left, size / PIECE, __ATOMIC_RELAXED);
    return mprotect(at, size, PROT_READ | PROT_WRITE);
}
static void unback(void *at, size_t size) {
    __atomic_fetch_add(&g_left, size / PIECE, __ATOMIC_RELAXED);
    assert(mmap(at, size, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == at);
}
static uint8_t *g_others; // a page that isn't ours
static int is_free(void *at, size_t size) { return !g_others || g_others < (uint8_t *)at || g_others >= (uint8_t *)at + size; }
static int zero(const uint8_t *p, size_t n) { return !p[0] && !memcmp(p, p + 1, n - 1); }
static void *many(void *arg) {
    const uint8_t mine = (uint8_t)(uintptr_t)arg;
    for (int i = 0; i < 300; i++) {
        uint8_t *p = pieces_map(64 * M, 0);
        assert(p && !pieces_use(p + 3 * M, 2 * M) && zero(p + 3 * M, 2 * M));
        memset(p + 3 * M, mine, 2 * M);
        pieces_give_back(p + 4 * M, M);
        assert(p[3 * M] == mine && p[4 * M - 1] == mine);
        pieces_unmap(p, 64 * M);
    }
    return NULL;
}
int main(void) {
    const size_t size = 2048ull * M;
    uint8_t *raw = mmap(NULL, size + PIECES_ALIGN, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    uint8_t *range = (uint8_t *)(((uintptr_t)raw + PIECES_ALIGN - 1) & ~(uintptr_t)(PIECES_ALIGN - 1));
    assert(raw != MAP_FAILED && !pieces_on() && !pieces_owns(range));
    assert(!pieces_start(range, size, (PiecesHow){back, unback, is_free}) && pieces_on() && pieces_owns(range) && !pieces_owns(range + size));

    assert(!pieces_too_large(512ull * M, 0) && pieces_too_large(1024ull * M, 0) && pieces_too_large(4096ull * M, 0));
    assert(!pieces_too_large(1024ull * M, 3) && !pieces_too_large(1024ull * M + 0x1000, 0)); // what is to be used, or isn't the allocator's own size
    uint8_t *a = pieces_map(64 * M, 0), *b = pieces_map(33 * M, 1), *c = pieces_map(16 * M, 1);
    assert(a == range && b == a + 64 * M && c == b + 64 * M); // each on a boundary of 32 MiB
    assert(pieces_taken() == 34 * M + 16 * M && pieces_reserved() == (64 + 34 + 16) * M);
    b[33 * M - 1] = 1, c[0] = 1;
    // Two announcements within one piece, one across two.
    const size_t before = pieces_taken();
    assert(!pieces_use(a, 0x10000) && !pieces_use(a + 0x20000, 0x10000) && pieces_taken() == before + PIECE);
    assert(!pieces_use(a + 4 * M - 0x1000, 0x2000) && pieces_taken() == before + 3 * PIECE);
    memset(a, 7, 0x10000), memset(a + 0x20000, 8, 0x10000);
    pieces_give_back(a, 0x10000); // the other one stays
    assert(a[0x20000] == 8 && a[0x2ffff] == 8 && pieces_taken() == before + 3 * PIECE);
    assert(!pieces_use(a, 0x10000) && zero(a, 0x10000));
    pieces_give_back(a, 0x30000);
    assert(pieces_taken() == before + 2 * PIECE);
    pieces_give_back(a, 0x30000); // twice does no harm
    assert(!pieces_use(a + 0x20000, 0x1000) && zero(a + 0x20000, 0x1000));
    memset(a + 0x20000, 9, 0x1000);
    pieces_give_back(a + 0x20800, 0x1000); // no whole page
    assert(a[0x20000] == 9 && a[0x20fff] == 9);
    // Unmapped addresses are used again, and their memory is free.
    pieces_unmap(a, 64 * M), pieces_unmap(b, 33 * M);
    assert(pieces_taken() == 16 * M && pieces_reserved() == 16 * M && pieces_use(a, 0x1000) == -1);
    assert(pieces_map(96 * M, 0) == a);
    pieces_unmap(a, 96 * M);
    // The end of a range alone.
    a = pieces_map(64 * M, 1);
    a[31 * M - 1] = 5, a[31 * M] = 6;
    pieces_unmap(a + 31 * M, 33 * M);
    assert(a[31 * M - 1] == 5 && pieces_reserved() == (16 + 32) * M);
    // In three parts, the borders within a piece: what is still mapped stays, and the last part frees the addresses.
    memset(a + 5 * M, 3, M);
    pieces_unmap(a, 5 * M), pieces_unmap(a + 6 * M, 26 * M - 1);
    assert(a[5 * M] == 3 && a[6 * M - 1] == 3 && pieces_reserved() == (16 + 2) * M && pieces_taken() == (16 + 2) * M);
    pieces_unmap(a + 5 * M, M);
    assert(pieces_reserved() == 16 * M);
    // Out of memory: nothing stays taken.
    const size_t left = g_left;
    g_left = 3;
    assert(!pieces_map(16 * M, 1) && g_left == 3 && pieces_reserved() == 16 * M);
    a = pieces_map(16 * M, 0);
    assert(a && pieces_use(a, 16 * M) == -1);
    pieces_unmap(a, 16 * M);
    assert(g_left == 3);
    g_left = left;
    assert(!pieces_map(4096ull * M, 0)); // more than there are addresses

    // Somebody else's page. c still has 128 to 144 MiB.
    a = pieces_map(16 * M, 0);
    assert(a == range);
    g_others = range + 70 * M;
    b = pieces_map(64 * M, 0);
    assert(b == range + 160 * M);
    uint8_t *d = pieces_map(16 * M, 0);
    assert(d == range + 32 * M);
    pieces_unmap(a, 16 * M), pieces_unmap(b, 64 * M), pieces_unmap(d, 16 * M);
    g_others = NULL;

    pthread_t t[4];
    for (uintptr_t i = 0; i < 4; i++) pthread_create(&t[i], NULL, many, (void *)(i + 1));
    for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
    // The way the game's allocator uses it.
    a = pieces_map(64 * M, 0);
    assert(!pieces_protect(a, 64 * M, 0) && pieces_taken() == 16 * M && !pieces_protect(a, 4 * M, PROT_READ | PROT_WRITE));
    memset(a, 4, 4 * M);
    assert(!pieces_advise(a, 4 * M, 8) && !pieces_protect(a, 4 * M, 0) && a[4 * M - 1] == 4); // may go, but needn't
    assert(!pieces_replace(a, M, PROT_READ | PROT_WRITE) && zero(a, M) && a[M] == 4);
    assert(!pieces_advise(a, 4 * M, 4) && pieces_taken() == 16 * M);
    pieces_unmap(a, 64 * M);
    pieces_unmap(c, 16 * M);
    assert(!pieces_taken() && !pieces_reserved() && g_left == 512);
    puts("ok");
}
