#include "blocks.h"
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef BG3_BIG_MALLOC // malloc comes here itself for some sizes (platform/switch2/big_malloc.c)
void *__real_malloc(size_t size);
void __real_free(void *at);
#define malloc __real_malloc
#define free __real_free
#endif

typedef struct {
    void *raw;      // as malloc gave it
    uintptr_t from; // the first step
    size_t steps, unused;
    uint8_t *used; // one byte per step
} Region;
enum { MOST_REGIONS = 1024 };
static Region g_region[MOST_REGIONS];
static int g_count;
static size_t g_taken;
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
    r.unused = r.steps;
    g_taken += size;
    g_region[g_count++] = r;
    return 0;
}
static void *region_cut(Region *r, size_t steps, size_t align) {
    if (r->unused < steps) return NULL;
    uintptr_t at = (r->from + align - 1) & ~(uintptr_t)(align - 1);
    for (size_t i; (i = (at - r->from) / BLOCKS_STEP) + steps <= r->steps;) {
        size_t n = steps;
        while (n && !r->used[i + n - 1]) n--; // from the end, to get past what is in the way at once
        if (!n) {
            memset(r->used + i, 1, steps);
            r->unused -= steps;
            return (void *)at;
        }
        at = (at + n * BLOCKS_STEP + align - 1) & ~(uintptr_t)(align - 1);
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
        memset(r->used + ((uintptr_t)at - r->from) / BLOCKS_STEP, 0, steps);
        if ((r->unused += steps) < r->steps) return;
        g_taken -= r->steps * BLOCKS_STEP;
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
