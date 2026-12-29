// The console's mutex with a short try before sleeping, on a stand-in of the system's that counts how often a thread would have slept.
#include <stdint.h>
#include <pthread.h>
#include <sched.h>
#include <time.h>
#include <switch.h> // the other tests' one, whose mutex is the Mac's own
#undef mutexTryLock
#define BIT(n) (1u << (n))
#define Mutex uint32_t
#define os_locks_try console_locks_try // os_mac.c has these, too
#define os_locks_tell console_locks_tell
static __thread uint32_t t_me;
static uint32_t g_slept, g_ids;
static uint32_t me(void) { return t_me ? t_me : (t_me = __atomic_add_fetch(&g_ids, 1, __ATOMIC_RELAXED)); }
static uint64_t armGetSystemTick(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
static uint64_t armNsToTicks(uint64_t ns) { return ns; }
static uint64_t armTicksToNs(uint64_t t) { return t; }
static int mutexTryLock(Mutex *m) {
    uint32_t zero = 0;
    return __atomic_compare_exchange_n(m, &zero, me(), 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}
void __real_mutexLock(Mutex *m) {
    __atomic_fetch_add(&g_slept, 1, __ATOMIC_RELAXED);
    while (!mutexTryLock(m)) sched_yield();
}
static void unlock(Mutex *m) { __atomic_store_n(m, 0, __ATOMIC_RELEASE); }
#include "../platform/switch2/quick_lock.c"
#include <assert.h>

static Mutex g_m;
static uint64_t g_sum;
static void *adds(void *n) {
    for (uint64_t i = 0; i < (uint64_t)(uintptr_t)n; i++) __wrap_mutexLock(&g_m), g_sum++, unlock(&g_m);
    return NULL;
}
static void *frees_soon(void *us) {
    const uint64_t from = armGetSystemTick();
    while (armGetSystemTick() - from < (uint64_t)(uintptr_t)us * 1000) { }
    unlock(&g_m);
    return NULL;
}
static uint32_t with(uint32_t value, uint32_t try_us, uint64_t free_us) { // how often a thread sleeps for a mutex that has this value and is free after so long
    pthread_t t;
    const uint32_t before = g_slept;
    g_m = value, os_locks_try(try_us);
    pthread_create(&t, NULL, frees_soon, (void *)(uintptr_t)free_us);
    __wrap_mutexLock(&g_m);
    assert(g_m == me());
    pthread_join(t, NULL);
    return g_slept - before;
}
int main(void) {
    os_locks_try(50);
    __wrap_mutexLock(&g_m);
    assert(g_m == me() && !g_slept && !g_n.taken); // a free one: nothing is counted
    assert(with(99, 1000000, 2000) == 0 && g_n.taken == 1 && g_n.got == 1 && g_n.ticks > 1000000); // free in time
    assert(with(99, 200, 20000) == 1 && g_n.taken == 2 && g_n.got == 1);                           // not in time
    assert(with(99, 0, 3000) == 1);                                                                // switched off: at once
    const uint64_t from = armGetSystemTick();
    assert(with(99 | BIT(30), 5000000, 3000) == 1 && armGetSystemTick() - from < 2000000000);       // somebody sleeps already: no trying for 5 s
    for (uint32_t us = 0; us <= 20; us += 20) { // only one at a time, both ways
        pthread_t t[6];
        g_m = 0, g_sum = 0, os_locks_try(us);
        for (int i = 0; i < 6; i++) pthread_create(t + i, NULL, adds, (void *)200000);
        for (int i = 0; i < 6; i++) pthread_join(t[i], NULL);
        assert(g_sum == 1200000 && !g_m);
        os_locks_tell(1);
    }
    puts("ok");
    return 0;
}
