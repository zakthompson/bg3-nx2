// The system library's mutex goes to sleep at once if it is taken, and then whoever has it has to call the system, too, and gives it to the thread that has slept
// longest. Ours are held for 1 or 2 us, but waiting for one took 14 us, 1.7 ms per frame over all threads that record Act 3 (log 486, unseen.c); the game's own
// locks try a hundred times first (platform/os/sync.c). So this tries for a short while before it sleeps. For every mutex of the program and the driver: the linker sends
// their calls here (--wrap in tools/build_switch2.sh). BG3_LOCK_TRY_US=<us>: how long; 0 as the library does it.
#include "../os/os.h"
#include <stdio.h>
#include <switch.h>

void __real_mutexLock(Mutex *m);
void __wrap_mutexLock(Mutex *m);
static uint32_t g_ticks; // how long it tries
static struct { uint64_t taken, got, ticks; } g_n; // mutexes that were taken; those then got without sleeping; time until they were got, either way

void os_locks_try(uint32_t us) { __atomic_store_n(&g_ticks, (uint32_t)armNsToTicks(us * 1000ull), __ATOMIC_RELAXED); }
void os_locks_tell(uint32_t frames) {
    const double taken = (double)__atomic_exchange_n(&g_n.taken, 0, __ATOMIC_RELAXED), got = (double)__atomic_exchange_n(&g_n.got, 0, __ATOMIC_RELAXED);
    const double ms = (double)armTicksToNs(__atomic_exchange_n(&g_n.ticks, 0, __ATOMIC_RELAXED)) / 1e6;
    fprintf(stderr, "[locks] per frame: %.1f mutexes were taken, %.1f of them got without sleeping; %.3f ms until they were got\n", taken / frames, got / frames, ms / frames);
}
void __wrap_mutexLock(Mutex *m) {
    if (__builtin_expect(mutexTryLock(m), 1)) return;
    const uint32_t most = __atomic_load_n(&g_ticks, __ATOMIC_RELAXED);
    const uint64_t from = armGetSystemTick();
    int got = 0;
    for (uint64_t now = from; !got && now - from < most; now = armGetSystemTick()) {
        const uint32_t has = __atomic_load_n((uint32_t *)m, __ATOMIC_RELAXED);
        if (has & BIT(30)) break; // somebody sleeps for it already, and gets it next
        if (!has) got = mutexTryLock(m);
    }
    if (!got) __real_mutexLock(m);
    __atomic_fetch_add(&g_n.taken, 1, __ATOMIC_RELAXED), __atomic_fetch_add(&g_n.got, (uint64_t)got, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_n.ticks, armGetSystemTick() - from, __ATOMIC_RELAXED);
}
