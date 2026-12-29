#include "sync.h"
#include "os.h"
#include "waits.h"
#include <limits.h>

#define L_EPERM 1
#define L_EAGAIN 11
#define L_EBUSY 16
#define L_EDEADLK 35
#define L_ETIMEDOUT 110

#define LOAD(p) __atomic_load_n(p, __ATOMIC_RELAXED)
#define CAS(p, old, new) \
    __atomic_compare_exchange_n(p, old, new, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)

enum { SPINS = 100 };
const OsWaits *os_waits;
// How long a mutex or a read-write lock that is taken is tried for before the thread sleeps; 0: SPINS times. The pause between two tries takes 40 to 140 cycles on
// the processors that the game was made for, and next to nothing on the console's, so there a hundred of them are over in less than a microsecond.
static uint32_t g_try_ns;
static struct { uint64_t taken, got, ns; } g_tried; // locks that were taken; those then got without sleeping; time until they were got, either way
void sync_try_ns(uint32_t ns) { __atomic_store_n(&g_try_ns, ns, __ATOMIC_RELAXED); }
void sync_tried(uint64_t to[3]) {
    to[0] = __atomic_exchange_n(&g_tried.taken, 0, __ATOMIC_RELAXED), to[1] = __atomic_exchange_n(&g_tried.got, 0, __ATOMIC_RELAXED), to[2] = __atomic_exchange_n(&g_tried.ns, 0, __ATOMIC_RELAXED);
}
static void count(uint64_t from, int got) {
    __atomic_fetch_add(&g_tried.taken, 1, __ATOMIC_RELAXED), __atomic_fetch_add(&g_tried.got, (uint64_t)got, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_tried.ns, os_monotonic_ns() - from, __ATOMIC_RELAXED);
}

static uint32_t self(void) {
    static __thread uint32_t tid;
    if (!tid) tid = (uint32_t)os_tid();
    return tid;
}

int64_t lx_until_ns(const struct timespec *until, int clock) {
    if (!until) return -1;
    int64_t at = until->tv_sec * 1000000000LL + until->tv_nsec;
    int64_t now = (int64_t)(clock == LX_CLOCK_MONOTONIC ? os_monotonic_ns() : os_realtime_ns());
    return at > now ? at - now : 0;
}

// ---- Mutex. state: 0 free, 1 locked, 2 locked with (possibly) someone waiting.
static int lock_slow(uint32_t *state, const struct timespec *until) {
    const uint32_t most = __atomic_load_n(&g_try_ns, __ATOMIC_RELAXED);
    const uint64_t from = os_monotonic_ns();
    for (int i = 0; most ? os_monotonic_ns() - from < most : i < SPINS; i++) {
        uint32_t s = LOAD(state);
        if (s == 0 && CAS(state, &s, 1)) return count(from, 1), 0;
        if (s == 2 && !most) break; // with a limit in time those that sleep needn't come first
        os_pause();
    }
    while (__atomic_exchange_n(state, 2, __ATOMIC_ACQUIRE) != 0) {
        int64_t left = lx_until_ns(until, LX_CLOCK_REALTIME);
        if (left == 0) return L_ETIMEDOUT;
        waits_futex_wait(state, 2, left);
    }
    count(from, 0);
    return 0;
}
static void unlock_raw(uint32_t *state) {
    if (__atomic_exchange_n(state, 0, __ATOMIC_RELEASE) == 2) waits_futex_wake(state, 1);
}

int gm_timedlock(GuestMutex *m, const struct timespec *until) {
    int kind = m->kind & 3;
    if ((kind == GM_RECURSIVE || kind == GM_ERRORCHECK) && LOAD(&m->owner) == self()) {
        if (kind == GM_ERRORCHECK) return L_EDEADLK;
        m->count++;
        return 0;
    }
    uint32_t zero = 0;
    if (!CAS(&m->state, &zero, 1)) {
        int e = lock_slow(&m->state, until);
        if (e) return e;
    }
    __atomic_store_n(&m->owner, self(), __ATOMIC_RELAXED);
    return 0;
}
int gm_lock(GuestMutex *m) { return gm_timedlock(m, 0); }
int gm_trylock(GuestMutex *m) {
    if ((m->kind & 3) == GM_RECURSIVE && LOAD(&m->owner) == self()) {
        m->count++;
        return 0;
    }
    uint32_t zero = 0;
    if (!CAS(&m->state, &zero, 1)) return L_EBUSY;
    __atomic_store_n(&m->owner, self(), __ATOMIC_RELAXED);
    return 0;
}
int gm_unlock(GuestMutex *m) {
    int kind = m->kind & 3;
    if (kind == GM_RECURSIVE || kind == GM_ERRORCHECK) {
        if (LOAD(&m->owner) != self()) return L_EPERM;
        if (m->count) {
            m->count--;
            return 0;
        }
    }
    __atomic_store_n(&m->owner, 0, __ATOMIC_RELAXED);
    unlock_raw(&m->state);
    return 0;
}

// ---- Condition variable. A waiter sleeps for as long as `seq` is what it was when it still held the mutex.
int gc_wait(GuestCond *c, GuestMutex *m, const struct timespec *until) {
    uint32_t seq = LOAD(&c->seq), depth = m->count;
    __atomic_fetch_add(&c->waiters, 1, __ATOMIC_SEQ_CST);
    m->count = 0;
    int e = gm_unlock(m);
    if (e) {
        m->count = depth;
        __atomic_fetch_sub(&c->waiters, 1, __ATOMIC_SEQ_CST);
        return e;
    }
    int64_t left = lx_until_ns(until, c->clock);
    if (left == 0 || waits_futex_wait(&c->seq, seq, left) == OS_TIMED_OUT) e = L_ETIMEDOUT;
    __atomic_fetch_sub(&c->waiters, 1, __ATOMIC_SEQ_CST);
    gm_lock(m);
    m->count = depth;
    return e;
}
static int notify(GuestCond *c, int n) {
    uint64_t before = __atomic_fetch_add(&c->both, 1ull << 32, __ATOMIC_SEQ_CST);
    if ((uint32_t)before) waits_futex_wake(&c->seq, n);
    return 0;
}
int gc_signal(GuestCond *c) { return notify(c, 1); }
int gc_broadcast(GuestCond *c) { return notify(c, INT_MAX); }

// ---- Reader/writer lock. Readers go first, as in glibc. state: WRITER, WAITING, and the number of readers.
#define WRITER 0x80000000u
#define WAITING 0x40000000u
#define READERS 0x3fffffffu

int gr_tryrdlock(GuestRwlock *r) {
    uint32_t s = LOAD(&r->state);
    while (!(s & WRITER))
        if (CAS(&r->state, &s, s + 1)) return 0;
    return L_EBUSY;
}
int gr_trywrlock(GuestRwlock *r) {
    uint32_t s = LOAD(&r->state);
    while (!(s & (WRITER | READERS)))
        if (CAS(&r->state, &s, s | WRITER)) return 0;
    return L_EBUSY;
}
static int rw_wait(GuestRwlock *r, int (*try)(GuestRwlock *), uint32_t busy) {
    const uint32_t most = __atomic_load_n(&g_try_ns, __ATOMIC_RELAXED);
    const uint64_t from = os_monotonic_ns();
    for (int i = 0; most ? os_monotonic_ns() - from < most : i < SPINS; i++) {
        if (try(r) == 0) return count(from, 1), 0;
        os_pause();
    }
    for (;;) {
        if (try(r) == 0) return count(from, 0), 0;
        uint32_t s = LOAD(&r->state);
        if (!(s & busy)) continue;
        if (!(s & WAITING) && !CAS(&r->state, &s, s | WAITING)) continue;
        waits_futex_wait(&r->state, s | WAITING, -1);
    }
}
int gr_rdlock(GuestRwlock *r) { return gr_tryrdlock(r) ? rw_wait(r, gr_tryrdlock, WRITER) : 0; }
int gr_wrlock(GuestRwlock *r) { return gr_trywrlock(r) ? rw_wait(r, gr_trywrlock, WRITER | READERS) : 0; }
int gr_unlock(GuestRwlock *r) {
    uint32_t s = LOAD(&r->state), n;
    do {
        n = s & WRITER ? 0 : (s & READERS) > 1 ? s - 1 : 0;
    } while (!__atomic_compare_exchange_n(&r->state, &s, n, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED));
    if (n == 0 && s & WAITING) waits_futex_wake(&r->state, INT_MAX);
    return 0;
}

// ---- Semaphore
int gs_trywait(GuestSem *s) {
    uint32_t v = LOAD(&s->value);
    while (v)
        if (CAS(&s->value, &v, v - 1)) return 0;
    return L_EAGAIN;
}
int gs_wait(GuestSem *s, const struct timespec *until) {
    for (int i = 0; i < SPINS; i++) {
        if (gs_trywait(s) == 0) return 0;
        os_pause();
    }
    int e = 0;
    __atomic_fetch_add(&s->waiters, 1, __ATOMIC_SEQ_CST);
    while (gs_trywait(s)) {
        int64_t left = lx_until_ns(until, LX_CLOCK_REALTIME);
        if (left == 0) {
            e = L_ETIMEDOUT;
            break;
        }
        waits_futex_wait(&s->value, 0, left);
    }
    __atomic_fetch_sub(&s->waiters, 1, __ATOMIC_SEQ_CST);
    return e;
}
int gs_post(GuestSem *s) {
    uint64_t before = __atomic_fetch_add(&s->both, 1, __ATOMIC_SEQ_CST);
    if (before >> 32) waits_futex_wake(&s->value, 1);
    return 0;
}
