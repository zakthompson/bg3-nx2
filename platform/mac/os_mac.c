// os.h on macOS, for the test harness.
#include "../os/os.h"
#include "../os/place.h"
#include "watch.h"
#include <errno.h>
#include <limits.h>
#include <os/clock.h>
#include <os/os_sync_wait_on_address.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>
#include <libkern/OSCacheControl.h>

void *os_map_fixed(uint64_t at, size_t size) {
    void *want = (void *)(uintptr_t)at;
    void *p = mmap(want, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0); // without MAP_FIXED: a hint
    if (p == want) return p;
    if (p != MAP_FAILED) munmap(p, size);
    return NULL;
}

static int is_free(uint64_t at, uint64_t size) {
    void *p = os_map_fixed(at, size);
    if (p) munmap(p, size);
    return p != NULL;
}
uint64_t os_free_place(uint64_t at, size_t size) { return place_find(at, size, 1ull << 39, NULL, 0, is_free); }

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
    word = watch_way_in(word); // wakers take the same way
    (void)*(volatile uint32_t *)word; // the kernel fails if nobody has used this address yet
    int r = timeout_ns < 0
        ? os_sync_wait_on_address(word, expected, 4, OS_SYNC_WAIT_ON_ADDRESS_NONE)
        : os_sync_wait_on_address_with_timeout(word, expected, 4, OS_SYNC_WAIT_ON_ADDRESS_NONE,
                                               OS_CLOCK_MACH_ABSOLUTE_TIME, timeout_ns ? (uint64_t)timeout_ns : 1);
    return r < 0 && errno == ETIMEDOUT ? OS_TIMED_OUT : 0;
}
void os_futex_wake(uint32_t *word, int count) {
    word = watch_way_in(word);
    int e = errno; // waking nobody counts as an error here, and callers may have set theirs already
    if (count == 1) os_sync_wake_by_address_any(word, 4, OS_SYNC_WAKE_BY_ADDRESS_NONE);
    else os_sync_wake_by_address_all(word, 4, OS_SYNC_WAKE_BY_ADDRESS_NONE);
    errno = e;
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
void os_exit(int code) { _exit(code); }
void os_thread_name(const char *name) { pthread_setname_np(name); }
void *os_thread_self(void) { return NULL; }
void os_stuck_report(const char *why) { (void)why; } // only for the console
void os_busy_report(const char *why) { (void)why; }
int os_thread_cores(const char *name, uint32_t n) { (void)name, (void)n; return 0; } // the same
int os_thread_prefer(const char *name, int on) { (void)name, (void)on; return 0; } // only for the console
void os_locks_try(uint32_t us) { (void)us; } // the same
void os_locks_tell(uint32_t frames) { (void)frames; }
void os_thread_name_other(void *thread, const char *name) { (void)thread, (void)name; }
uint64_t os_thread_cpu_ns(void) { return clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID); }
int os_thread_ahead(void) { return pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0); }
void os_yield(void) { sched_yield(); }
void os_sleep_ns(uint64_t ns) {
    struct timespec t = {(time_t)(ns / 1000000000), (long)(ns % 1000000000)};
    nanosleep(&t, NULL);
}
uint64_t os_monotonic_ns(void) { return watch_clock(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)); }
uint64_t os_realtime_ns(void) { return clock_gettime_nsec_np(CLOCK_REALTIME); }
void os_random(void *out, size_t size) { arc4random_buf(out, size); }
void os_log_now(void) {}
int os_cpu_count(void) { return 6; } // as many as the console has
extern const char _mh_execute_header[];
uint64_t os_program_start(void) { return (uint64_t)(uintptr_t)_mh_execute_header; }
size_t os_read_other(uint64_t from, void *out, size_t size) {
    mach_vm_size_t n = 0;
    return mach_vm_read_overwrite(mach_task_self(), from, size, (mach_vm_address_t)(uintptr_t)out, &n) ? 0 : (size_t)n;
}
void os_sample_threads(const char *always, uint64_t (*at)(const OsSample *s), void (*got)(void *to, const OsSample *s), void *to) {
    thread_act_array_t t;
    mach_msg_type_number_t n;
    const thread_act_t self = mach_thread_self();
    if (task_threads(mach_task_self(), &t, &n)) return;
    for (mach_msg_type_number_t i = 0; i < n; i++) {
        thread_basic_info_data_t b;
        arm_thread_state64_t s;
        mach_msg_type_number_t size = THREAD_BASIC_INFO_COUNT, state = ARM_THREAD_STATE64_COUNT;
        char name[64] = "";
        if (t[i] != self && !thread_info(t[i], THREAD_BASIC_INFO, (thread_info_t)&b, &size) && (always || b.run_state == TH_STATE_RUNNING)) {
            const pthread_t p = pthread_from_mach_thread_np(t[i]);
            if (p) pthread_getname_np(p, name, sizeof name);
            const int waits = b.run_state != TH_STATE_RUNNING;
            if ((!waits || !strcmp(name, always)) && !thread_get_state(t[i], ARM_THREAD_STATE64, (thread_state_t)&s, &state)) {
                static uint64_t words[OS_STACK_WORDS];
                OsSample one = {.name = name, .pc = arm_thread_state64_get_pc(s), .x4 = s.__x[4], .sp = arm_thread_state64_get_sp(s), .waits = waits, .stack = words};
                const uint64_t from = at ? at(&one) : 0;
                one.words = !from || from & 7 ? 0 : os_read_other(from, words, sizeof words) / sizeof *words;
                got(to, &one);
            }
        }
        mach_port_deallocate(mach_task_self(), t[i]);
    }
    mach_port_deallocate(mach_task_self(), self);
    vm_deallocate(mach_task_self(), (vm_address_t)t, n * sizeof *t);
}
void os_thread_times(char *text, size_t size) { if (text && size) *text = 0; }
uint64_t os_busiest_thread_ns(void) { return 0; }
void os_driver_times(char *text, size_t size) { if (text && size) *text = 0; }
