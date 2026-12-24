// os.h on macOS, for the test harness.
#include "../os/os.h"
#include <errno.h>
#include <limits.h>
#include <os/clock.h>
#include <os/os_sync_wait_on_address.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>
#include <libkern/OSCacheControl.h>

void *os_map_fixed(uint64_t at, size_t size, uint64_t hole_at, size_t hole) {
    void *want = (void *)(uintptr_t)at;
    void *p = mmap(want, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0); // without MAP_FIXED: a hint
    if (p == want) {
        uint64_t from = (hole_at + 0x3fff) & ~0x3fffull, to = (hole_at + hole) & ~0x3fffull; // whole pages, here of 16 KiB
        if (to > from) mprotect((void *)(uintptr_t)from, to - from, PROT_NONE); // so that a mistake shows
        return p;
    }
    if (p != MAP_FAILED) munmap(p, size);
    return NULL;
}

int os_code_alloc(OsCode *c, size_t size) {
    size = (size + 0x3fff) & ~(size_t)0x3fff;
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (p == MAP_FAILED) return -1;
    *c = (OsCode){p, (uint64_t)(uintptr_t)p, size, NULL};
    return 0;
}
int os_code_seal(OsCode *c) {
    sys_icache_invalidate(c->rw, c->size);
    int e = mprotect(c->rw, c->size, PROT_READ | PROT_EXEC);
    c->rw = NULL;
    return e;
}

// The console's numbers, so that the game makes the same choices here.
static uint64_t megabytes(const char *name, uint64_t otherwise) {
    const char *e = getenv(name);
    return (e ? strtoull(e, NULL, 10) : otherwise) << 20;
}
uint64_t os_total_memory(void) { return megabytes("BG3_TOTAL_MB", 8800); }
uint64_t os_free_memory(void) { return megabytes("BG3_FREE_MB", 6000); }

int os_futex_wait(uint32_t *word, uint32_t expected, int64_t timeout_ns) {
    int r = timeout_ns < 0
        ? os_sync_wait_on_address(word, expected, 4, OS_SYNC_WAIT_ON_ADDRESS_NONE)
        : os_sync_wait_on_address_with_timeout(word, expected, 4, OS_SYNC_WAIT_ON_ADDRESS_NONE,
                                               OS_CLOCK_MACH_ABSOLUTE_TIME, timeout_ns ? (uint64_t)timeout_ns : 1);
    return r < 0 && errno == ETIMEDOUT ? OS_TIMED_OUT : 0;
}
void os_futex_wake(uint32_t *word, int count) {
    if (count == 1) os_sync_wake_by_address_any(word, 4, OS_SYNC_WAKE_BY_ADDRESS_NONE);
    else os_sync_wake_by_address_all(word, 4, OS_SYNC_WAKE_BY_ADDRESS_NONE);
}

int os_tid(void) {
    static uint32_t next = 1000;
    static __thread int tid;
    if (!tid) tid = (int)__atomic_fetch_add(&next, 1, __ATOMIC_RELAXED);
    return tid;
}
typedef struct { void (*fn)(void *); void *arg; } Start;
static void *entry(void *p) {
    Start s = *(Start *)p;
    free(p);
    s.fn(s.arg);
    return NULL;
}
int os_thread_start(void (*fn)(void *), void *arg, size_t host_stack) {
    Start *s = malloc(sizeof *s);
    *s = (Start){fn, arg};
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, host_stack);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    int e = pthread_create(&t, &a, entry, s);
    pthread_attr_destroy(&a);
    if (e) free(s);
    return e ? -1 : 0;
}
void os_thread_exit(void) { pthread_exit(NULL); }
void os_thread_name(const char *name) { pthread_setname_np(name); }
void os_yield(void) { sched_yield(); }
void os_sleep_ns(uint64_t ns) {
    struct timespec t = {(time_t)(ns / 1000000000), (long)(ns % 1000000000)};
    nanosleep(&t, NULL);
}
uint64_t os_monotonic_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
uint64_t os_realtime_ns(void) { return clock_gettime_nsec_np(CLOCK_REALTIME); }
void os_random(void *out, size_t size) { arc4random_buf(out, size); }
int os_cpu_count(void) {
    const char *e = getenv("BG3_CPUS");
    return e ? atoi(e) : 7;
}
