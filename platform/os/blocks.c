#include "blocks.h"
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef BG3_BIG_MALLOC // malloc comes here itself for some sizes (platform/switch2/big_malloc.c)
void *__real_malloc(size_t size);
void *__real_calloc(size_t n, size_t size); // the wrapped one may want a block, and this is called with the lock held
void __real_free(void *at);
#define malloc __real_malloc
#define calloc __real_calloc
#define free __real_free
#endif

typedef struct {
    void *raw;      // as malloc gave it
    uintptr_t from; // the first step
    size_t steps, unused, low, high; // everything before `low` and from `high` on is in use
    uint8_t *used; // one byte per step
} Region;
enum { MOST_REGIONS = 1024, LARGE = (8 << 20) / BLOCKS_STEP };
static Region g_region[MOST_REGIONS];
static int g_count;
static size_t g_taken, g_unused; // bytes
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static int region_add(size_t size) {
    if (g_count == MOST_REGIONS) return -1;
    Region r = {.raw = malloc(size + BLOCKS_STEP), .steps = size / BLOCKS_STEP};
    if (!r.raw) return -1;
    if (!(r.used = calloc(r.steps, 1))) {
        free(r.raw);
        return -1;
    }
    r.from = ((uintptr_t)r.raw + BLOCKS_STEP - 1) & ~(uintptr_t)(BLOCKS_STEP - 1);
    r.unused = r.high = r.steps;
    g_taken += size, g_unused += size;
    g_region[g_count++] = r;
    return 0;
}
static void *region_cut(Region *r, size_t steps, size_t align) {
    if (r->unused < steps) return NULL;
    while (r->low < r->steps && r->used[r->low]) r->low++;
    while (r->high && r->used[r->high - 1]) r->high--;
    if (r->low + steps > r->high) return NULL;
    const uintptr_t first = r->from + r->low * BLOCKS_STEP, end = r->from + r->high * BLOCKS_STEP, size = steps * BLOCKS_STEP;
    const int large = steps >= LARGE || align <= BLOCKS_STEP; // goes to the end
    uintptr_t at = large ? (end - size) & ~(uintptr_t)(align - 1) : (first + align - 1) & ~(uintptr_t)(align - 1);
    while (at >= first && at + size <= end) {
        const size_t i = (at - r->from) / BLOCKS_STEP;
        size_t n = 0; // to get past what is in the way at once, from the side it is on
        if (large) while (n < steps && !r->used[i + n]) n++;
        else for (n = steps; n && !r->used[i + n - 1];) n--;
        if (n == (large ? steps : 0)) {
            memset(r->used + i, 1, steps);
            r->unused -= steps, g_unused -= size;
            return (void *)at;
        }
        at = large ? (at + n * BLOCKS_STEP - size) & ~(uintptr_t)(align - 1) : (at + n * BLOCKS_STEP + align - 1) & ~(uintptr_t)(align - 1);
    }
    return NULL;
}
static void *cut(size_t size, size_t align) {
    if (!size || size > SIZE_MAX / 2) return NULL;
    if (align < BLOCKS_STEP) align = BLOCKS_STEP;
    size_t steps = (size + BLOCKS_STEP - 1) / BLOCKS_STEP;
    void *p = NULL;
    for (int i = 0; i < g_count && !p; i++) p = region_cut(&g_region[i], steps, align);
    if (p) return p;
    size_t least = steps * BLOCKS_STEP + align - BLOCKS_STEP; // enough wherever it starts
    // Near the end of memory there is no room for a whole region, but there still are gaps within the allocator's 32 MiB chunks.
    static const size_t sizes[] = {BLOCKS_REGION, 288 << 20, 127 << 20, 63 << 20, 31 << 20, 15 << 20};
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++)
        if (least < sizes[i] && !region_add(sizes[i])) return region_cut(&g_region[g_count - 1], steps, align);
    return region_add(least) ? NULL : region_cut(&g_region[g_count - 1], steps, align);
}
static void give_back(void *at, size_t size) {
    size_t steps = (size + BLOCKS_STEP - 1) / BLOCKS_STEP;
    for (int i = 0; i < g_count; i++) {
        Region *r = &g_region[i];
        if ((uintptr_t)at < r->from || (uintptr_t)at - r->from >= r->steps * BLOCKS_STEP) continue;
        const size_t first = ((uintptr_t)at - r->from) / BLOCKS_STEP;
        memset(r->used + first, 0, steps);
        if (first < r->low) r->low = first;
        if (first + steps > r->high) r->high = first + steps;
        g_unused += steps * BLOCKS_STEP;
        if ((r->unused += steps) < r->steps) return;
        g_taken -= r->steps * BLOCKS_STEP, g_unused -= r->steps * BLOCKS_STEP;
        free(r->raw);
        free(r->used);
        *r = g_region[--g_count];
        return;
    }
}
void *blocks_alloc(size_t size, size_t align) {
    pthread_mutex_lock(&g_lock);
    void *p = cut(size, align);
    pthread_mutex_unlock(&g_lock);
    return p;
}
void blocks_free(void *at, size_t size) {
    pthread_mutex_lock(&g_lock);
    give_back(at, size);
    pthread_mutex_unlock(&g_lock);
}
size_t blocks_taken(void) { return g_taken; }
size_t blocks_unused(void) { return g_unused; }
size_t blocks_largest(void) {
    size_t most = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_count; i++)
        for (size_t k = 0, n = 0; k < g_region[i].steps; k++) {
            n = g_region[i].used[k] ? 0 : n + 1;
            if (n > most) most = n;
        }
    pthread_mutex_unlock(&g_lock);
    return most * BLOCKS_STEP;
}
size_t blocks_room(size_t size) {
    size_t n = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_count; i++) {
        const Region *r = &g_region[i];
        for (size_t k = ((r->from + size - 1) / size * size - r->from) / BLOCKS_STEP, steps = size / BLOCKS_STEP; k + steps <= r->steps; k += steps)
            n += !memchr(r->used + k, 1, steps);
    }
    pthread_mutex_unlock(&g_lock);
    return n;
}
int blocks_reserve(size_t size) {
    pthread_mutex_lock(&g_lock);
    const int r = region_add(size & ~(size_t)(BLOCKS_STEP - 1));
    pthread_mutex_unlock(&g_lock);
    return r;
}
