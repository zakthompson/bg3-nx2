#include "pages.h"
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef __APPLE__
static void *memalign(size_t align, size_t size) {
    void *p = NULL;
    return posix_memalign(&p, align, size) ? NULL : p;
}
#else
#include <malloc.h>
#endif

enum { PER_CHUNK = PAGES_CHUNK / PAGES_PAGE, WORDS = PER_CHUNK / 64, MOST_CHUNKS = 2048 };
typedef struct {
    uint8_t *at;
    int free, longest; // longest: no free run is longer than this
    uint64_t used[WORDS];
} Chunk;
static Chunk *g_chunk[MOST_CHUNKS]; // sorted by address
static int g_count;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static int is_used(const Chunk *c, int i) { return c->used[i / 64] >> (i % 64) & 1; }
static void mark(Chunk *c, int from, int n, int used) {
    for (int i = from; i < from + n; i++) {
        if (is_used(c, i) == used) continue;
        c->used[i / 64] ^= 1ull << (i % 64);
        c->free += used ? -1 : 1;
    }
}
// The first free run of n pages, or -1, and then what the longest one is.
static int find_run(Chunk *c, int n) {
    int longest = 0;
    for (int i = 0; i < PER_CHUNK;) {
        if (c->used[i / 64] == ~0ull && i % 64 == 0) {
            i += 64;
            continue;
        }
        if (is_used(c, i)) {
            i++;
            continue;
        }
        int from = i;
        while (i < PER_CHUNK && !is_used(c, i) && i - from < n) i++;
        if (i - from == n) return from;
        if (i - from > longest) longest = i - from;
    }
    c->longest = longest;
    return -1;
}
static int chunk_after(const void *at) { // the number of the first chunk that starts after `at`
    int lo = 0, hi = g_count;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if ((uintptr_t)g_chunk[mid]->at <= (uintptr_t)at) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}
static int owner(const void *at, size_t size) {
    int i = chunk_after(at) - 1;
    return i >= 0 && (uintptr_t)at - (uintptr_t)g_chunk[i]->at + size <= PAGES_CHUNK ? i : -1;
}

void *pages_alloc(size_t size) {
    int n = (int)((size + PAGES_PAGE - 1) / PAGES_PAGE);
    if (!n || size > PAGES_MOST) return NULL;
    uint8_t *p = NULL;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_count && !p; i++) {
        Chunk *c = g_chunk[i];
        if (c->free < n || c->longest < n) continue;
        int at = find_run(c, n);
        if (at < 0) continue;
        mark(c, at, n, 1);
        p = c->at + (size_t)at * PAGES_PAGE;
    }
    if (!p && g_count < MOST_CHUNKS) {
        Chunk *c = calloc(1, sizeof *c);
        if (c && (c->at = memalign(PAGES_CHUNK, PAGES_CHUNK))) {
            c->free = c->longest = PER_CHUNK;
            mark(c, 0, n, 1);
            int i = chunk_after(c->at);
            memmove(g_chunk + i + 1, g_chunk + i, (size_t)(g_count++ - i) * sizeof *g_chunk);
            g_chunk[i] = c;
            p = c->at;
        } else free(c);
    }
    pthread_mutex_unlock(&g_lock);
    return p;
}
int pages_free(void *at, size_t size) {
    pthread_mutex_lock(&g_lock);
    int i = owner(at, size);
    if (i >= 0) {
        Chunk *c = g_chunk[i];
        mark(c, (int)(((uint8_t *)at - c->at) / PAGES_PAGE), (int)((size + PAGES_PAGE - 1) / PAGES_PAGE), 0);
        c->longest = PER_CHUNK; // not known; the next search finds out
        int spare = 0; // chunks that are all free; one is kept
        if (c->free == PER_CHUNK)
            for (int k = 0; k < g_count; k++) spare += g_chunk[k]->free == PER_CHUNK;
        if (spare > 1) {
            free(c->at);
            free(c);
            memmove(g_chunk + i, g_chunk + i + 1, (size_t)(--g_count - i) * sizeof *g_chunk);
        }
    }
    pthread_mutex_unlock(&g_lock);
    return i >= 0;
}
int pages_owns(const void *at, size_t size) {
    pthread_mutex_lock(&g_lock);
    int i = owner(at, size);
    pthread_mutex_unlock(&g_lock);
    return i >= 0;
}
size_t pages_taken(void) { return (size_t)g_count * PAGES_CHUNK; }
