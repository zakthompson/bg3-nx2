// BG3_SPLIT_TEST=<letters>: whether memory can be used safely while the kernel changes what lies beside it in the same 2 MiB. One part of each 2 MiB is
// changed there and back by this thread, while three others use the rest. A fault ends the program, so the log's last line says which it was:
//   A the neighbour is mapped somewhere else (as the game's pieces are), B is made uncached, C is marked for the graphics chip (all as the driver does it);
//   small letters: the three don't write but clean the processor's cache for it, as vkEndCommandBuffer does for commands in cached memory.
// BG3_SEGMENT_LOG=1: a line for each time the driver takes or gives back a segment.
#include "switch2.h"
#include "../os/blocks.h"
#include "../os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

enum { WHOLE = 2 << 20, PART = 1 << 20, COUNT = 256, USERS = 3 };
void switch2_spread(void); // spread.c
static uint8_t *g_at;
static uint32_t g_now, g_clean, g_stop, g_running;
static uint64_t g_done[USERS];
static void use(void *with) {
    const int me = (int)(intptr_t)with;
    switch2_spread();
    while (!__atomic_load_n(&g_stop, __ATOMIC_RELAXED)) {
        uint8_t *at = g_at + (size_t)__atomic_load_n(&g_now, __ATOMIC_RELAXED) * WHOLE + PART + me * 64;
        const int clean = (int)__atomic_load_n(&g_clean, __ATOMIC_RELAXED);
        for (size_t i = 0; i < PART; i += 4096)
            if (clean) __asm__ volatile("dc civac, %0" : : "r"(at + i) : "memory");
            else *(volatile uint32_t *)(void *)(at + i) += 1;
        __atomic_fetch_add(&g_done[me], PART / 4096, __ATOMIC_RELAXED);
    }
    __atomic_fetch_sub(&g_running, 1, __ATOMIC_RELEASE);
}
Result __real_svcUnknown80(void *at, u64 size, u32 mask, u32 value);
Result __real_svcSetMemoryAttribute(void *at, u64 size, u32 mask, u32 value);
void switch2_split_test(const char *which) {
    if (!(g_at = blocks_alloc((size_t)COUNT * WHOLE, WHOLE))) return;
    memset(g_at, 1, (size_t)COUNT * WHOLE);
    g_running = USERS;
    for (int i = 0; i < USERS; i++) os_thread_start(use, (void *)(intptr_t)i, 0x4000);
    for (; *which; which++) {
        const char kind = (char)(*which & ~0x20);
        __atomic_store_n(&g_clean, *which != kind, __ATOMIC_RELAXED);
        fprintf(stderr, "[split] %c begins\n", *which), os_log_now();
        uint64_t before = 0, after = 0;
        for (int i = 0; i < USERS; i++) before += __atomic_load_n(&g_done[i], __ATOMIC_RELAXED);
        const uint64_t from = os_monotonic_ns();
        uint32_t changes = 0, failed = 0;
        Result last = 0;
        while (os_monotonic_ns() - from < 4000000000ull) {
            const uint32_t k = changes++ % COUNT;
            uint8_t *at = g_at + (size_t)k * WHOLE;
            __atomic_store_n(&g_now, k, __ATOMIC_RELAXED);
            os_sleep_ns(20000);
            Result rc = kind == 'A' ? switch2_try_map(at, PART) : kind == 'B' ? __real_svcSetMemoryAttribute(at, PART, MemAttr_IsUncached, MemAttr_IsUncached) : __real_svcUnknown80(at, PART, 0x20, 0x20);
            if (R_FAILED(rc)) { failed++, last = rc; continue; }
            os_sleep_ns(20000);
            if (kind == 'B') rc = __real_svcSetMemoryAttribute(at, PART, MemAttr_IsUncached, 0);
            if (kind == 'C') rc = __real_svcUnknown80(at, PART, 0x20, 0);
            if (R_FAILED(rc)) failed++, last = rc;
        }
        for (int i = 0; i < USERS; i++) after += __atomic_load_n(&g_done[i], __ATOMIC_RELAXED);
        fprintf(stderr, "[split] %c: %u changes, %u failed (0x%x), %llu uses meanwhile, no fault\n", *which, changes, failed, last, (unsigned long long)(after - before)), os_log_now();
    }
    __atomic_store_n(&g_stop, 1, __ATOMIC_RELAXED);
    while (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) os_sleep_ns(1000000);
    blocks_free(g_at, (size_t)COUNT * WHOLE);
    fprintf(stderr, "[split] end\n");
}

static int telling(void) {
    static int on = -1;
    if (on < 0) on = getenv("BG3_SEGMENT_LOG") && atoi(getenv("BG3_SEGMENT_LOG"));
    return on;
}
Result __wrap_svcUnknown80(void *at, u64 size, u32 mask, u32 value) {
    if (telling()) fprintf(stderr, "[segment] %p, %llu KiB: %s begins\n", at, (unsigned long long)size >> 10, value ? "taking" : "giving back");
    const Result rc = __real_svcUnknown80(at, size, mask, value);
    if (telling()) fprintf(stderr, "[segment] %p: 0x%x\n", at, rc);
    return rc;
}
Result __wrap_svcSetMemoryAttribute(void *at, u64 size, u32 mask, u32 value) {
    if (telling()) fprintf(stderr, "[segment] %p, %llu KiB: %s begins\n", at, (unsigned long long)size >> 10, value ? "uncached" : "cached again");
    const Result rc = __real_svcSetMemoryAttribute(at, size, mask, value);
    if (telling()) fprintf(stderr, "[segment] %p: attribute 0x%x\n", at, rc);
    return rc;
}
