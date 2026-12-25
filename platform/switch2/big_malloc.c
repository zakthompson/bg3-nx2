// malloc's requests of 16 to 64 MiB, served from blocks.h instead.
//
// The console's allocator fits such a request into one of its 32 MiB chunks, never across two, so two of 16 MiB + 64 KiB,
// which is what the graphics driver takes its memory in, need 64 MiB. Of 8942 MiB only 4529 could be used like that
// (tests/console_heap_test.c), and Act 3 ended with "growth of 0x1000000 bytes failed" while 780 MiB were free.
// The linker sends the whole program's calls here (--wrap in tools/build_switch2.sh).
#include "../os/blocks.h"
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#ifndef __real_malloc // the test has its own
void *__real_malloc(size_t size);
void *__real_realloc(void *at, size_t size);
void __real_free(void *at);
size_t __real_malloc_usable_size(void *at);
#endif

enum { BIG_LEAST = 16 << 20, BIG_MOST = 64 << 20, BIG_COUNT = 1024 };
static struct { void *at; size_t size; } g_big[BIG_COUNT];
static int g_bigs;
static pthread_mutex_t g_big_lock = PTHREAD_MUTEX_INITIALIZER;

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
    if (at) g_big[g_bigs].at = at, g_big[g_bigs++].size = size;
    pthread_mutex_unlock(&g_big_lock);
    return at;
}
void *__wrap_malloc(size_t size) {
    const int big = size >= BIG_LEAST && size < BIG_MOST;
    void *at = big ? big_alloc(size) : NULL;
    if (!at) at = __real_malloc(size);
    // The heap is used up, but one of the regions may still have room.
    if (!at && !big && size >= BLOCKS_STEP / 4 && size < BIG_MOST) at = big_alloc(size);
    return at;
}
void __wrap_free(void *at) {
    if (may_be_big(at)) {
        pthread_mutex_lock(&g_big_lock);
        const int i = big_find(at);
        const size_t size = i < 0 ? 0 : g_big[i].size;
        if (size) g_big[i] = g_big[--g_bigs];
        pthread_mutex_unlock(&g_big_lock);
        if (size) {
            blocks_free(at, size);
            return;
        }
    }
    __real_free(at);
}
void *__wrap_realloc(void *at, size_t size) {
    const size_t old = big_size(at);
    if (!old) return __real_realloc(at, size);
    if (!size) return __wrap_free(at), NULL;
    void *to = __wrap_malloc(size);
    if (to) memcpy(to, at, old < size ? old : size), __wrap_free(at);
    return to;
}
size_t __wrap_malloc_usable_size(void *at) {
    const size_t size = big_size(at);
    return size ? size : __real_malloc_usable_size(at);
}
