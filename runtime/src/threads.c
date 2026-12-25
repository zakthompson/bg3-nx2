// The game's pthread and semaphore calls, for targets that use platform/os. Android's version is pthread_shim.c.
//
// Locks live in the game's own memory (platform/os/sync.h). A guest pthread_t is a pointer to `Thread`.
#include "bg3_cpu.h"
#include "../../platform/os/linux_api.h"
#include "../../platform/os/os.h"
#include "../../platform/os/sync.h"
#include "../../platform/os/waits.h"
#include "waits.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOG(...) do { fprintf(stderr, "[thread] " __VA_ARGS__); fputc('\n', stderr); } while (0)
#define ARG(T, n) ((T)(uintptr_t)SYSV_ARG##n(c))
enum { L_ESRCH = 3, L_EAGAIN = 11, L_EINVAL = 22, L_EDEADLK = 35 };
enum { HOST_STACK = 1 << 20, KEYS = 1024 };

typedef struct Thread {
    uint64_t fn, arg, result;
    size_t stack;
    uint32_t done, refs; // refs: the thread itself, and whoever may still join it
    int tid;
    char name[16];
    void *os; // from os_thread_self
    Bg3ThreadState *ts;
} Thread;

void bg3_print_stack(const Bg3ThreadState *ts, uint64_t sp);

static Thread g_main = {.refs = 2, .name = "main"};
static __thread Thread *t_self;
static Thread *self(void) {
    if (!t_self) {
        t_self = &g_main;
        g_main.tid = os_tid();
        g_main.ts = bg3_current_thread();
    }
    return t_self;
}
static Thread *g_threads[512]; // for the list below
static void listed(Thread *t, int on) {
    for (size_t i = 0; i < sizeof g_threads / sizeof *g_threads; i++) {
        Thread *old = on ? NULL : t;
        if (__atomic_compare_exchange_n(&g_threads[i], &old, on ? t : NULL, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return;
    }
}
// Where every thread is, for finding out why nothing happens. Safe enough for a debugging aid: nothing is stopped.
void bg3_list_threads(void) {
    for (int i = -1; i < (int)(sizeof g_threads / sizeof *g_threads); i++) {
        Thread *t = i < 0 ? &g_main : g_threads[i];
        if (!t || !t->ts) continue;
        const char *import = bg3_tramp_name(t->ts->cpu.rip);
        const uint64_t *low = (const uint64_t *)((uintptr_t)t->ts->stack_mem + 4096); // after the guard page
        size_t size = t->ts->stack_size - 4096, unused = 0;
        while (unused < size / 8 && !low[unused]) unused++;
        fprintf(stderr, "[threads] %-16s %6d  stack %zu of %zu KiB used, last call out %s\n", t->name, t->tid,
                (size - unused * 8) >> 10, size >> 10, import ? import : "unknown");
        bg3_print_stack(t->ts, t->ts->cpu.r[R_RSP]);
    }
}
static void release(Thread *t) {
    if (__atomic_sub_fetch(&t->refs, 1, __ATOMIC_ACQ_REL) == 0) free(t);
}

// Return addresses on a thread's stack, as far as they can be told from other numbers.
void bg3_print_stack(const Bg3ThreadState *ts, uint64_t sp) {
    const uint64_t low = (uint64_t)(uintptr_t)ts->stack_mem, end = low + ts->stack_size;
    if (sp < low || sp >= end) return;
    fprintf(stderr, "    stack:");
    for (int found = 0; sp < end && found < 24; sp += 8) {
        uint64_t v = *(const uint64_t *)(uintptr_t)sp;
        uint8_t p[6];
        if (!bg3_elf_read_code(v - 6, p, 6)) continue;
        if (p[1] != 0xe8 && p[4] != 0xff && p[3] != 0xff && p[0] != 0xff) continue; // not after a call
        fprintf(stderr, " %llx", (unsigned long long)v);
        found++;
    }
    fputc('\n', stderr);
}

// ---- Thread-specific values
static struct { uint32_t used; uint64_t dtor; } g_keys[KEYS];
static __thread void *t_values[KEYS];

static uint64_t f_getspecific(uint64_t k) { return k < KEYS ? (uint64_t)(uintptr_t)t_values[k] : 0; }
static uint64_t f_setspecific(uint64_t k, uint64_t v) {
    if (k >= KEYS || !g_keys[k].used) return L_EINVAL;
    t_values[k] = (void *)(uintptr_t)v;
    return 0;
}
static int32_t s_key_create(SeCpu *c) {
    for (uint32_t i = 0; i < KEYS; i++) {
        uint32_t zero = 0;
        if (g_keys[i].used || !__atomic_compare_exchange_n(&g_keys[i].used, &zero, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) continue;
        g_keys[i].dtor = SYSV_ARG1(c);
        *ARG(uint32_t *, 0) = i;
        return sysv_ret(c, 0);
    }
    return sysv_ret(c, L_EAGAIN);
}
static int32_t s_key_delete(SeCpu *c) {
    uint64_t k = SYSV_ARG0(c);
    if (k >= KEYS || !g_keys[k].used) return sysv_ret(c, L_EINVAL);
    g_keys[k].dtor = 0;
    __atomic_store_n(&g_keys[k].used, 0, __ATOMIC_RELEASE);
    return sysv_ret(c, 0);
}
static void run_dtors(SeCpu *c) {
    for (int pass = 0, any = 1; pass < 4 && any; pass++) {
        any = 0;
        for (int i = 0; i < KEYS; i++) {
            void *v = t_values[i];
            uint64_t dtor = g_keys[i].dtor;
            t_values[i] = NULL;
            if (!v || !dtor) continue;
            bg3_call_guest(c, dtor, (uint64_t)(uintptr_t)v, 0, 0, 0, 0, 0);
            any = 1;
        }
    }
}

// ---- Threads
static void finish(Thread *t, uint64_t result) {
    t->result = result;
    __atomic_store_n(&t->done, 1, __ATOMIC_RELEASE);
    waits_futex_wake(&t->done, INT_MAX);
    release(t);
}
static void entry(void *p) {
    Thread *t = t_self = p;
    t->tid = os_tid();
    t->os = os_thread_self();
    os_thread_name(t->name);
    Bg3ThreadState *ts = bg3_thread_create_state(t->stack);
    if (!ts) {
        LOG("no memory for a thread with a %zu KiB stack", t->stack >> 10);
        finish(t, 0);
        return;
    }
    t->ts = ts;
    listed(t, 1);
    uint64_t r = bg3_call_guest(&ts->cpu, t->fn, t->arg, 0, 0, 0, 0, 0);
    if (ts->cpu.error) LOG("%s (%d) stopped with error %d at 0x%llx", t->name, t->tid, ts->cpu.error, (unsigned long long)ts->cpu.rip);
    run_dtors(&ts->cpu);
    listed(t, 0);
    bg3_thread_destroy_state(ts);
    finish(t, r);
}
typedef struct { size_t stack; int detached; } Attr; // in the game's pthread_attr_t
enum { DEFAULT_STACK = 8 << 20 };

static int32_t s_create(SeCpu *c) {
    const Attr *a = ARG(const Attr *, 1);
    Thread *t = calloc(1, sizeof *t);
    int detached = a && a->detached == 1;
    t->fn = SYSV_ARG2(c);
    t->arg = SYSV_ARG3(c);
    t->stack = a && a->stack ? a->stack : DEFAULT_STACK;
    t->refs = detached ? 1 : 2;
    snprintf(t->name, sizeof t->name, "thread");
    *ARG(uint64_t *, 0) = (uint64_t)(uintptr_t)t; // before it starts: it may look
    if (os_thread_start(entry, t, HOST_STACK)) {
        LOG("couldn't start a thread");
        free(t);
        return sysv_ret(c, L_EAGAIN);
    }
    return sysv_ret(c, 0);
}
static int32_t s_join(SeCpu *c) {
    Thread *t = ARG(Thread *, 0);
    uint64_t *out = ARG(uint64_t *, 1);
    if (!t) return sysv_ret(c, L_ESRCH);
    if (t == self()) return sysv_ret(c, L_EDEADLK);
    WAITS_FROM_CPU("join", c);
    while (!__atomic_load_n(&t->done, __ATOMIC_ACQUIRE)) waits_futex_wait(&t->done, 0, -1);
    if (out) *out = t->result;
    release(t);
    return sysv_ret(c, 0);
}
static int32_t s_detach(SeCpu *c) {
    Thread *t = ARG(Thread *, 0);
    if (!t) return sysv_ret(c, L_ESRCH);
    release(t);
    return sysv_ret(c, 0);
}
static int32_t s_exit(SeCpu *c) {
    Thread *t = self();
    uint64_t result = SYSV_ARG0(c);
    Bg3ThreadState *ts = bg3_current_thread();
    if (ts) {
        run_dtors(&ts->cpu);
        listed(t, 0);
        bg3_thread_destroy_state(ts);
    }
    finish(t, result);
    os_thread_exit();
}
static int32_t s_setname(SeCpu *c) {
    Thread *t = ARG(Thread *, 0);
    const char *name = ARG(const char *, 1);
    if (!t || !name) return sysv_ret(c, L_EINVAL);
    snprintf(t->name, sizeof t->name, "%.15s", name);
    if (t == self()) os_thread_name(t->name);
    else if (t->os) os_thread_name_other(t->os, t->name);
    if (getenv("BG3_LOG_THREADS")) LOG("%d is %s (stack %zu KiB)", t->tid, name, t->stack >> 10);
    return sysv_ret(c, 0);
}
static int32_t s_getname(SeCpu *c) {
    const Thread *t = ARG(const Thread *, 0);
    snprintf(ARG(char *, 1), (size_t)SYSV_ARG2(c), "%s", t ? t->name : "");
    return sysv_ret(c, 0);
}
const char *bg3_thread_name(void) { return self()->name; }
int bg3_thread_tid(void) { return self()->tid; }

static int32_t s_ok(SeCpu *c) { return sysv_ret(c, 0); }
static int32_t s_attr_init(SeCpu *c) {
    memset(ARG(void *, 0), 0, 56);
    ARG(Attr *, 0)->stack = DEFAULT_STACK;
    return sysv_ret(c, 0);
}
static int32_t s_attr_setstack(SeCpu *c) { ARG(Attr *, 0)->stack = SYSV_ARG1(c); return sysv_ret(c, 0); }
static int32_t s_attr_getstack(SeCpu *c) { *ARG(uint64_t *, 1) = ARG(Attr *, 0)->stack; return sysv_ret(c, 0); }
static int32_t s_attr_setdetach(SeCpu *c) { ARG(Attr *, 0)->detached = (int)SYSV_ARG1(c); return sysv_ret(c, 0); }
static int32_t s_attr_getdetach(SeCpu *c) { *ARG(int *, 1) = ARG(Attr *, 0)->detached; return sysv_ret(c, 0); }
// With fewer than 8 cores the game makes one worker thread for urgent work and one for the rest, with 8 or 9 four of each,
// from 10 on six. Four suit the console's 6 cores better than one: loading takes little more than half the time. It is also
// what the game does on a Steam Deck.
int bg3_cpus_for_game(void) {
    static int n;
    if (!n) {
        const char *e = getenv("BG3_CPUS");
        int have = os_cpu_count(), want = e ? atoi(e) : have < 8 ? 8 : have;
        n = want < 1 ? 1 : want > 63 ? 63 : want;
    }
    return n;
}
static int32_t s_getaffinity(SeCpu *c) {
    size_t n = SYSV_ARG1(c);
    uint64_t *set = ARG(uint64_t *, 2);
    memset(set, 0, n);
    if (n >= 8) set[0] = (1ull << bg3_cpus_for_game()) - 1;
    return sysv_ret(c, 0);
}

// Spin loops in the game end in a yield. After a few in a row, sleep instead, so that whoever it is waiting for can run.
void bg3_smart_yield(void) {
    static __thread uint64_t last;
    static __thread uint32_t row;
    uint64_t now = os_monotonic_ns();
    row = now - last > 50000 ? 0 : row + 1;
    if (row < 16) os_pause();
    else if (row < 64) os_yield();
    else os_sleep_ns(row < 256 ? 10000 : 50000);
    last = row < 64 ? now : os_monotonic_ns();
    if (waits()) os_waits->spun(row, now);
}
void bg3_pin_render_thread(void) { self(); }

// ---- Locks. The f_ functions take native arguments, the way translated code calls them.
#define M(x) ((GuestMutex *)(uintptr_t)(x))
#define C(x) ((GuestCond *)(uintptr_t)(x))
#define R(x) ((GuestRwlock *)(uintptr_t)(x))
#define S(x) ((GuestSem *)(uintptr_t)(x))
#define T(x) ((const struct timespec *)(uintptr_t)(x))
static uint64_t f_mutex_lock(uint64_t m) { WAITS_FROM("mutex"); return (uint64_t)gm_lock(M(m)); }
static uint64_t f_mutex_trylock(uint64_t m) { return (uint64_t)gm_trylock(M(m)); }
static uint64_t f_mutex_unlock(uint64_t m) { return (uint64_t)gm_unlock(M(m)); }
static uint64_t f_mutex_timedlock(uint64_t m, uint64_t t) { WAITS_FROM("mutex"); return (uint64_t)gm_timedlock(M(m), T(t)); }
static uint64_t f_mutex_init(uint64_t m, uint64_t attr) {
    memset(M(m), 0, sizeof(GuestMutex));
    if (attr) M(m)->kind = *(const int32_t *)(uintptr_t)attr & 3;
    return 0;
}
static uint64_t f_cond_init(uint64_t x, uint64_t attr) {
    memset(C(x), 0, sizeof(GuestCond));
    if (attr) C(x)->clock = *(const int32_t *)(uintptr_t)attr;
    return 0;
}
static uint64_t f_cond_wait(uint64_t x, uint64_t m) { WAITS_FROM("signal"); return (uint64_t)gc_wait(C(x), M(m), NULL); }
static uint64_t f_cond_timedwait(uint64_t x, uint64_t m, uint64_t t) { WAITS_FROM("timed signal"); return (uint64_t)gc_wait(C(x), M(m), T(t)); }
static uint64_t f_cond_signal(uint64_t x) { return (uint64_t)gc_signal(C(x)); }
static uint64_t f_cond_broadcast(uint64_t x) { return (uint64_t)gc_broadcast(C(x)); }
static uint64_t f_rwlock_init(uint64_t r) { memset(R(r), 0, sizeof(GuestRwlock)); return 0; }
static uint64_t f_rdlock(uint64_t r) { WAITS_FROM("read lock"); return (uint64_t)gr_rdlock(R(r)); }
static uint64_t f_tryrdlock(uint64_t r) { return (uint64_t)gr_tryrdlock(R(r)); }
static uint64_t f_wrlock(uint64_t r) { WAITS_FROM("write lock"); return (uint64_t)gr_wrlock(R(r)); }
static uint64_t f_trywrlock(uint64_t r) { return (uint64_t)gr_trywrlock(R(r)); }
static uint64_t f_rwunlock(uint64_t r) { return (uint64_t)gr_unlock(R(r)); }
static uint64_t sem_result(int e) {
    if (!e) return 0;
    Bg3ThreadState *ts = bg3_current_thread();
    if (ts) ts->guest_errno = e;
    return UINT64_MAX;
}
static uint64_t f_sem_init(uint64_t s, uint64_t shared, uint64_t value) {
    (void)shared;
    memset(S(s), 0, sizeof(GuestSem));
    S(s)->value = (uint32_t)value;
    return 0;
}
static uint64_t f_sem_wait(uint64_t s) { WAITS_FROM("semaphore"); return sem_result(gs_wait(S(s), NULL)); }
static uint64_t f_sem_timedwait(uint64_t s, uint64_t t) { WAITS_FROM("timed semaphore"); return sem_result(gs_wait(S(s), T(t))); }
static uint64_t f_sem_post(uint64_t s) { return sem_result(gs_post(S(s))); }
static uint64_t f_spin_init(uint64_t s) { __atomic_store_n((uint32_t *)(uintptr_t)s, 0, __ATOMIC_RELEASE); return 0; }
static uint64_t f_spin_lock(uint64_t s) {
    WAITS_FROM("spin lock");
    for (int i = 0; __atomic_exchange_n((uint32_t *)(uintptr_t)s, 1, __ATOMIC_ACQUIRE); i++)
        if (i < 64) os_pause(); else bg3_smart_yield();
    return 0;
}
static uint64_t f_yield(void) { WAITS_FROM("yields"); bg3_smart_yield(); return 0; }
static uint64_t f_self(void) { return (uint64_t)(uintptr_t)self(); }
static uint64_t f_equal(uint64_t a, uint64_t b) { return a == b; }

static int32_t s_once(SeCpu *c) {
    uint32_t *state = ARG(uint32_t *, 0); // 0 not yet, 1 running, 2 done, 3 running and someone waits
    uint32_t s = 0;
    if (__atomic_load_n(state, __ATOMIC_ACQUIRE) == 2) return sysv_ret(c, 0);
    if (__atomic_compare_exchange_n(state, &s, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE)) {
        bg3_call_guest(c, SYSV_ARG1(c), 0, 0, 0, 0, 0, 0);
        if (__atomic_exchange_n(state, 2, __ATOMIC_RELEASE) == 3) waits_futex_wake(state, INT_MAX);
        return sysv_ret(c, 0);
    }
    WAITS_FROM_CPU("once", c);
    while (s != 2) {
        if (s == 1 && !__atomic_compare_exchange_n(state, &s, 3, 0, __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE)) continue;
        waits_futex_wait(state, 3, -1);
        s = __atomic_load_n(state, __ATOMIC_ACQUIRE);
    }
    return sysv_ret(c, 0);
}
static int32_t s_attr32_init(SeCpu *c) { *ARG(int32_t *, 0) = 0; return sysv_ret(c, 0); }
static int32_t s_attr32_set(SeCpu *c) { *ARG(int32_t *, 0) = (int32_t)SYSV_ARG1(c); return sysv_ret(c, 0); }
static int32_t s_attr32_get(SeCpu *c) { *ARG(int32_t *, 1) = *ARG(int32_t *, 0); return sysv_ret(c, 0); }

// The same functions for callers that go through SeCpu.
#define SLOW0(f) static int32_t f##_slow(SeCpu *c) { return sysv_ret(c, f()); }
#define SLOW1(f) static int32_t f##_slow(SeCpu *c) { return sysv_ret(c, f(SYSV_ARG0(c))); }
#define SLOW2(f) static int32_t f##_slow(SeCpu *c) { return sysv_ret(c, f(SYSV_ARG0(c), SYSV_ARG1(c))); }
#define SLOW3(f) static int32_t f##_slow(SeCpu *c) { return sysv_ret(c, f(SYSV_ARG0(c), SYSV_ARG1(c), SYSV_ARG2(c))); }
SLOW1(f_getspecific) SLOW2(f_setspecific) SLOW1(f_mutex_lock) SLOW1(f_mutex_trylock) SLOW1(f_mutex_unlock)
SLOW2(f_mutex_timedlock) SLOW2(f_mutex_init) SLOW2(f_cond_init) SLOW2(f_cond_wait) SLOW3(f_cond_timedwait)
SLOW1(f_cond_signal) SLOW1(f_cond_broadcast) SLOW1(f_rwlock_init) SLOW1(f_rdlock) SLOW1(f_tryrdlock) SLOW1(f_wrlock)
SLOW1(f_trywrlock) SLOW1(f_rwunlock) SLOW3(f_sem_init) SLOW1(f_sem_wait) SLOW2(f_sem_timedwait) SLOW1(f_sem_post)
SLOW1(f_spin_init) SLOW1(f_spin_lock) SLOW0(f_yield) SLOW0(f_self) SLOW2(f_equal)

void bg3_register_pthread_shims(void) {
    bg3_waits_start();
#define FAST(name, f) bg3_register_fast_trampoline(name, f##_slow, (const void *)f)
    FAST("pthread_getspecific", f_getspecific);
    FAST("pthread_setspecific", f_setspecific);
    FAST("pthread_mutex_init", f_mutex_init);
    FAST("pthread_mutex_lock", f_mutex_lock);
    FAST("pthread_mutex_trylock", f_mutex_trylock);
    FAST("pthread_mutex_timedlock", f_mutex_timedlock);
    FAST("pthread_mutex_unlock", f_mutex_unlock);
    FAST("pthread_cond_init", f_cond_init);
    FAST("pthread_cond_wait", f_cond_wait);
    FAST("pthread_cond_timedwait", f_cond_timedwait);
    FAST("pthread_cond_signal", f_cond_signal);
    FAST("pthread_cond_broadcast", f_cond_broadcast);
    FAST("pthread_rwlock_init", f_rwlock_init);
    FAST("pthread_rwlock_rdlock", f_rdlock);
    FAST("pthread_rwlock_tryrdlock", f_tryrdlock);
    FAST("pthread_rwlock_wrlock", f_wrlock);
    FAST("pthread_rwlock_trywrlock", f_trywrlock);
    FAST("pthread_rwlock_unlock", f_rwunlock);
    FAST("sem_init", f_sem_init);
    FAST("sem_wait", f_sem_wait);
    FAST("sem_timedwait", f_sem_timedwait);
    FAST("sem_post", f_sem_post);
    FAST("pthread_spin_init", f_spin_init);
    FAST("pthread_spin_lock", f_spin_lock);
    FAST("pthread_spin_unlock", f_spin_init);
    FAST("pthread_yield", f_yield);
    FAST("sched_yield", f_yield);
    FAST("pthread_self", f_self);
    FAST("pthread_equal", f_equal);

    static const struct { const char *name; Bg3HostHandler fn; } slow[] = {
        {"pthread_create", s_create}, {"pthread_join", s_join}, {"pthread_detach", s_detach}, {"pthread_exit", s_exit},
        {"pthread_once", s_once}, {"pthread_key_create", s_key_create}, {"pthread_key_delete", s_key_delete},
        {"pthread_setname_np", s_setname}, {"pthread_getname_np", s_getname},
        {"pthread_getaffinity_np", s_getaffinity}, {"pthread_setaffinity_np", s_ok},
        {"pthread_setschedprio", s_ok}, {"pthread_setschedparam", s_ok}, {"pthread_getschedparam", s_ok},
        {"pthread_sigmask", s_ok}, {"pthread_cancel", s_ok}, {"pthread_atfork", s_ok},
        {"pthread_attr_init", s_attr_init}, {"pthread_getattr_np", s_attr_init}, {"pthread_attr_destroy", s_ok},
        {"pthread_attr_setstacksize", s_attr_setstack}, {"pthread_attr_getstacksize", s_attr_getstack},
        {"pthread_attr_setdetachstate", s_attr_setdetach}, {"pthread_attr_getdetachstate", s_attr_getdetach},
        {"pthread_attr_setschedpolicy", s_ok}, {"pthread_attr_setschedparam", s_ok}, {"pthread_attr_getschedparam", s_ok},
        {"pthread_attr_setaffinity_np", s_ok}, {"pthread_attr_setinheritsched", s_ok}, {"pthread_attr_setscope", s_ok},
        {"pthread_mutexattr_init", s_attr32_init}, {"pthread_mutexattr_destroy", s_ok},
        {"pthread_mutexattr_settype", s_attr32_set}, {"pthread_mutexattr_gettype", s_attr32_get},
        {"pthread_mutexattr_setpshared", s_ok}, {"pthread_mutexattr_setprotocol", s_ok}, {"pthread_mutexattr_setrobust", s_ok},
        {"pthread_mutex_destroy", s_ok},
        {"pthread_condattr_init", s_attr32_init}, {"pthread_condattr_destroy", s_ok},
        {"pthread_condattr_setclock", s_attr32_set}, {"pthread_condattr_setpshared", s_ok}, {"pthread_cond_destroy", s_ok},
        {"pthread_rwlockattr_init", s_ok}, {"pthread_rwlockattr_destroy", s_ok}, {"pthread_rwlock_destroy", s_ok},
        {"pthread_spin_destroy", s_ok}, {"sem_destroy", s_ok}};
    for (size_t i = 0; i < sizeof slow / sizeof *slow; i++) bg3_register_trampoline(slow[i].name, slow[i].fn);
}
