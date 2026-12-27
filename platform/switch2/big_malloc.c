// The program's requests of 128 KiB and more, served from blocks.h instead of the console's allocator, and a count of the others.
//
// That allocator fits a request of 16 MiB or more into one of its 32 MiB chunks or begins a new one, so two of 16 MiB + 64 KiB,
// which is what the graphics driver takes its memory in, need 64 MiB: of 8942 MiB only 4529 could be used like that
// (tests/console_heap_test.c). Act 3 twice ended with "growth of 0x1000000 bytes failed", with 780 and 700 MiB free.
// Since nearly all memory is one region (main.c) that allocator only has the rest, so all that adds up must come here. That includes the
// driver's chunks of 4 MiB + 64 KiB, 830 MiB in the menu: with a limit of 16 MiB they used up the rest and the game crashed (logs 38, 39).
// With a limit of 1 MiB what was left ran full in Act 3 all the same: 35 to 90 of 768 MiB were free, and in some runs none (logs 199 to 208). From 128 KiB on,
// 158 MiB and more stay free (log 209). Below that the steps of 64 KiB would waste too much.
// The linker sends the whole program's calls here (--wrap in tools/build_switch2.sh).
#include "../os/blocks.h"
#include "../os/os.h"
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifndef __real_malloc // the test has its own
void *__real_malloc(size_t size);
void *__real_calloc(size_t n, size_t size);
void *__real_memalign(size_t align, size_t size);
void *__real_realloc(void *at, size_t size);
void __real_free(void *at);
size_t __real_malloc_usable_size(void *at);
size_t __real_heapGetFreeSize(void);
#endif

enum { BIG_LEAST = 128 << 10, BIG_COUNT = 1 << 14 };
static struct { void *at; size_t size; } g_big[BIG_COUNT];
static int g_bigs;
static size_t g_big_sum;
static size_t g_big_least = BIG_LEAST; // BG3_BIG_LEAST=<KiB>
void switch2_big_from(size_t least) { __atomic_store_n(&g_big_least, least, __ATOMIC_RELAXED); } // any time: what is given back is looked up
static pthread_mutex_t g_big_lock = PTHREAD_MUTEX_INITIALIZER;

// ---- What the rest consists of: live bytes by size, and by who asked for the larger ones.
enum { CLASSES = 6, HELD = 1 << 14, WHO = 256, NOTED = 32 << 10 };
static const char *const g_class_name[CLASSES] = {"1K", "16K", "64K", "256K", "1M", "16M"};
static int64_t g_class_bytes[CLASSES], g_class_count[CLASSES];
static struct { uintptr_t at, who; size_t size; } g_held[HELD]; // open addressing; `at` 1: was in use
static int64_t g_not_held;
static pthread_mutex_t g_held_lock = PTHREAD_MUTEX_INITIALIZER;
static int class_of(size_t size) { return size <= 1 << 10 ? 0 : size <= 16 << 10 ? 1 : size <= 64 << 10 ? 2 : size <= 256 << 10 ? 3 : size <= 1 << 20 ? 4 : 5; }
static void count(void *at, const void *who, int sign) {
    if (!at) return;
    const size_t size = __real_malloc_usable_size(at);
    const int c = class_of(size);
    __atomic_fetch_add(&g_class_bytes[c], sign * (int64_t)size, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_class_count[c], sign, __ATOMIC_RELAXED);
    if (size < NOTED) return;
    pthread_mutex_lock(&g_held_lock);
    int spare = -1;
    for (unsigned i = (unsigned)((uintptr_t)at >> 12) * 2654435761u >> 18, n = 0; n < HELD; n++, i = (i + 1) % HELD) {
        if (g_held[i].at > 1 && g_held[i].at != (uintptr_t)at) continue;
        if (g_held[i].at == (uintptr_t)at) {
            if (sign < 0) g_held[i].at = 1;
            else g_held[i].who = (uintptr_t)who, g_held[i].size = size;
            spare = -2;
            break;
        }
        if (spare == -1) spare = (int)i;
        if (!g_held[i].at) break;
    }
    if (sign > 0 && spare >= 0) g_held[spare].at = (uintptr_t)at, g_held[spare].who = (uintptr_t)who, g_held[spare].size = size;
    else if (spare != -2) g_not_held++;
    pthread_mutex_unlock(&g_held_lock);
}
// One line: how much there is of each size, and the addresses that hold most of the larger ones, counted from this function on.
void switch2_heap_report(char *out, size_t room) {
    size_t n = (size_t)snprintf(out, room, "large requests %zu MiB in %d; up to", g_big_sum >> 20, g_bigs);
    for (int c = 0; c < CLASSES && n < room; c++)
        n += (size_t)snprintf(out + n, room - n, " %s: %lld MiB in %lld%s", g_class_name[c], (long long)(g_class_bytes[c] >> 20), (long long)g_class_count[c], c < CLASSES - 1 ? "," : ";");
    static struct { uintptr_t who; size_t size; int count; } sum[WHO]; // only the monitor comes here
    int whos = 0;
    pthread_mutex_lock(&g_held_lock);
    for (int i = 0; i < HELD; i++) {
        if (g_held[i].at < 2) continue;
        int k = 0;
        while (k < whos && sum[k].who != g_held[i].who) k++;
        if (k == whos) {
            if (whos == WHO) continue;
            sum[whos].who = g_held[i].who, sum[whos].size = 0, sum[whos++].count = 0;
        }
        sum[k].size += g_held[i].size, sum[k].count++;
    }
    pthread_mutex_unlock(&g_held_lock);
    for (int shown = 0; shown < 12 && n < room; shown++) {
        int most = -1;
        for (int k = 0; k < whos; k++) if (sum[k].size >= 1 << 20 && (most < 0 || sum[k].size > sum[most].size)) most = k;
        if (most < 0) break;
        n += (size_t)snprintf(out + n, room - n, " %+lld: %zu MiB in %d,", (long long)(sum[most].who - (uintptr_t)switch2_heap_report), sum[most].size >> 20, sum[most].count);
        sum[most].size = 0;
    }
    if (n < room && g_not_held) snprintf(out + n, room - n, " %lld not in the list", (long long)g_not_held);
}
size_t switch2_large_requests(void) { return g_big_sum; }

static int big_find(const void *at) { // under the lock
    for (int i = 0; i < g_bigs; i++)
        if (g_big[i].at == at) return i;
    return -1;
}
static int may_be_big(const void *at) { return at && !((uintptr_t)at % BLOCKS_STEP); } // hardly any other address is
static size_t big_size(const void *at) {
    if (!may_be_big(at)) return 0;
    pthread_mutex_lock(&g_big_lock);
    const int i = big_find(at);
    const size_t size = i < 0 ? 0 : g_big[i].size;
    pthread_mutex_unlock(&g_big_lock);
    return size;
}
static void *big_alloc(size_t size) {
    pthread_mutex_lock(&g_big_lock);
    void *at = g_bigs < BIG_COUNT ? blocks_alloc(size, BLOCKS_STEP) : NULL;
    if (at) g_big[g_bigs].at = at, g_big[g_bigs++].size = size, g_big_sum += size;
    pthread_mutex_unlock(&g_big_lock);
    return at;
}
// When the console's heap is used up there may still be room in the region. A small request then wastes most of a step, but gets something.
static void *or_block(void *at, size_t size) {
    static int64_t times;
    if (at || !size) return at;
    at = big_alloc(size);
    const int64_t n = __atomic_add_fetch(&times, 1, __ATOMIC_RELAXED);
    if (!at || !(n & (n - 1))) {
        char text[120];
        snprintf(text, sizeof text, "[mem] the console's heap has no room for %zu bytes (%lld times): %s\n", size, (long long)n, at ? "from the region" : "refused");
        fputs(text, stderr);
        if (!at) os_log_now(); // whoever asked may crash next
    }
    return at;
}
static void *get(size_t size, const void *who) {
    void *at = size >= __atomic_load_n(&g_big_least, __ATOMIC_RELAXED) ? big_alloc(size) : NULL;
    if (at || !(at = __real_malloc(size))) return or_block(at, size);
    count(at, who, 1);
    return at;
}
static void *get_aligned(size_t align, size_t size, const void *who) {
    void *at = size >= __atomic_load_n(&g_big_least, __ATOMIC_RELAXED) && align <= BLOCKS_STEP ? big_alloc(size) : NULL;
    if (at) return at;
    if (!(at = __real_memalign(align, size))) return align <= BLOCKS_STEP ? or_block(at, size) : NULL;
    count(at, who, 1);
    return at;
}
void *__wrap_malloc(size_t size) { return get(size, __builtin_return_address(0)); }
void *__wrap_calloc(size_t n, size_t size) {
    size_t all;
    if (__builtin_mul_overflow(n, size, &all)) return NULL;
    void *at = all < __atomic_load_n(&g_big_least, __ATOMIC_RELAXED) ? __real_calloc(n, size) : NULL;
    if (at) return count(at, __builtin_return_address(0), 1), at;
    return (at = get(all, __builtin_return_address(0))) ? memset(at, 0, all) : NULL;
}
void *__wrap_memalign(size_t align, size_t size) { return get_aligned(align, size, __builtin_return_address(0)); }
void *__wrap_aligned_alloc(size_t align, size_t size) { return get_aligned(align, size, __builtin_return_address(0)); }
int __wrap_posix_memalign(void **out, size_t align, size_t size) {
    void *at = get_aligned(align, size, __builtin_return_address(0));
    if (at) *out = at;
    return at ? 0 : ENOMEM;
}
void __wrap_free(void *at) {
    if (may_be_big(at)) {
        pthread_mutex_lock(&g_big_lock);
        const int i = big_find(at);
        const size_t size = i < 0 ? 0 : g_big[i].size;
        if (size) g_big[i] = g_big[--g_bigs], g_big_sum -= size;
        pthread_mutex_unlock(&g_big_lock);
        if (size) {
            blocks_free(at, size);
            return;
        }
    }
    count(at, NULL, -1);
    __real_free(at);
}
void *__wrap_realloc(void *at, size_t size) {
    const size_t old = big_size(at);
    if (!at) return get(size, __builtin_return_address(0));
    if (old || size >= __atomic_load_n(&g_big_least, __ATOMIC_RELAXED)) {
        const size_t had = old ? old : __real_malloc_usable_size(at);
        if (!size) return __wrap_free(at), NULL;
        void *to = get(size, __builtin_return_address(0));
        if (to) memcpy(to, at, had < size ? had : size), __wrap_free(at);
        return to;
    }
    count(at, NULL, -1);
    const size_t had = __real_malloc_usable_size(at);
    void *to = __real_realloc(at, size);
    count(to ? to : size ? at : NULL, __builtin_return_address(0), 1);
    if (!to && size && (to = or_block(NULL, size))) memcpy(to, at, had < size ? had : size), __wrap_free(at); // no room to grow there
    return to;
}
// The C library's own requests, for files that are opened, strdup, asprintf and posix_memalign. Those went past all this and got nothing when the
// console's heap was full, and not everyone checks: the driver clears what it got from posix_memalign in any case.
static void *for_library(void *at, size_t size, const void *who) {
    static int told;
    if (at && big_size(at) && size < __atomic_load_n(&g_big_least, __ATOMIC_RELAXED) && __atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) < 20) {
        char text[120];
        snprintf(text, sizeof text, "[mem] the C library would have got nothing: %zu bytes for %+lld\n", size, (long long)((intptr_t)who - (intptr_t)switch2_heap_report));
        fputs(text, stderr);
    }
    return at;
}
void *__wrap__malloc_r(void *r, size_t size) { return (void)r, for_library(get(size, __builtin_return_address(0)), size, __builtin_return_address(0)); }
void *__wrap__calloc_r(void *r, size_t n, size_t size) { return (void)r, for_library(__wrap_calloc(n, size), n * size, __builtin_return_address(0)); }
void *__wrap__memalign_r(void *r, size_t align, size_t size) { return (void)r, for_library(get_aligned(align, size, __builtin_return_address(0)), size, __builtin_return_address(0)); }
void *__wrap__realloc_r(void *r, void *at, size_t size) { return (void)r, for_library(__wrap_realloc(at, size), size, __builtin_return_address(0)); }
void __wrap__free_r(void *r, void *at) { (void)r, __wrap_free(at); }
size_t __wrap_malloc_usable_size(void *at) {
    const size_t size = big_size(at);
    return size ? size : __real_malloc_usable_size(at);
}
// The driver tells the game from this how much graphics memory there is.
size_t __wrap_heapGetFreeSize(void) { return __real_heapGetFreeSize() + blocks_unused(); }
