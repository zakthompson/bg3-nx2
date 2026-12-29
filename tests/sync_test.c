// Hammers platform/os/sync.c from several threads. Prints "ok", or stops at the first failure.
#include <pthread.h>
#include "../platform/os/os.h"
#include "../platform/os/sync.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { printf("failed: %s, line %d\n", #x, __LINE__); exit(1); } } while (0)
enum { THREADS = 8, ROUNDS = 100000 };
static uint32_t done;
static void run(void (*fn)(void *)) {
    done = 0;
    for (long i = 0; i < THREADS; i++) CHECK(os_thread_start(fn, (void *)i, 1 << 20) == 0);
    for (uint32_t d; (d = __atomic_load_n(&done, __ATOMIC_ACQUIRE)) < THREADS;) os_futex_wait(&done, d, -1);
}
static void finish(void) { __atomic_fetch_add(&done, 1, __ATOMIC_RELEASE); os_futex_wake(&done, INT_MAX); }

static GuestMutex m, rec = {.kind = GM_RECURSIVE}, err = {.kind = GM_ERRORCHECK};
static long total, rec_total;
static void locks(void *id) {
    (void)id;
    for (int i = 0; i < ROUNDS; i++) { gm_lock(&m); total++; gm_unlock(&m); }
    for (int i = 0; i < ROUNDS / 10; i++) {
        gm_lock(&rec); gm_lock(&rec); CHECK(gm_trylock(&rec) == 0);
        rec_total++;
        gm_unlock(&rec); gm_unlock(&rec); gm_unlock(&rec);
    }
    finish();
}

static GuestCond not_empty, not_full;
static int queue[4], head, count;
static long sum;
static void queues(void *id) {
    for (int i = 1; i <= ROUNDS / 10; i++) {
        gm_lock(&m);
        if ((long)id & 1) {
            while (count == 4) gc_wait(&not_full, &m, NULL);
            queue[(head + count++) % 4] = i;
            gc_signal(&not_empty);
        } else {
            while (count == 0) gc_wait(&not_empty, &m, NULL);
            sum += queue[head]; head = (head + 1) % 4; count--;
            gc_broadcast(&not_full);
        }
        gm_unlock(&m);
    }
    finish();
}

static GuestRwlock rw;
static long a, b;
static void readers(void *id) {
    for (int i = 0; i < ROUNDS / 5; i++) {
        if ((long)id < 2) { gr_wrlock(&rw); a++; b++; gr_unlock(&rw); }
        else { gr_rdlock(&rw); CHECK(a == b); gr_unlock(&rw); }
    }
    finish();
}

static GuestSem ping, pong;
static void sems(void *id) {
    for (int i = 0; i < ROUNDS / 10; i++) {
        if ((long)id & 1) { gs_post(&ping); gs_wait(&pong, NULL); }
        else { gs_wait(&ping, NULL); gs_post(&pong); }
    }
    finish();
}

static void *frees_later(void *unused) { // waits for the mutex that main has for 20 ms
    (void)unused;
    gm_lock(&m), gm_unlock(&m);
    return NULL;
}
int main(void) {
    for (uint32_t ns = 0; ns <= 10000; ns += 10000) { // a hundred tries, and tries for 10 us
        uint64_t tried[3];
        total = rec_total = 0, sum = count = 0, a = b = 0;
        sync_try_ns(ns), sync_tried(tried);
        run(locks);
        CHECK(total == THREADS * ROUNDS && rec_total == THREADS * (ROUNDS / 10));
        CHECK(gm_lock(&err) == 0 && gm_lock(&err) == 35 && gm_unlock(&err) == 0 && gm_unlock(&err) == 1);
        run(queues);
        CHECK(sum == THREADS / 2 * (long)(ROUNDS / 10) * (ROUNDS / 10 + 1) / 2 && count == 0);
        run(readers);
        CHECK(a == 2 * (ROUNDS / 5) && a == b && rw.state == 0);
        run(sems);
        CHECK(ping.value == 0 && pong.value == 0 && ping.waiters == 0);
        sync_tried(tried);
        CHECK(tried[0] && tried[1] <= tried[0] && tried[2]);
        // One that stays taken: it does sleep in the end, and gets it.
        gm_lock(&m);
        pthread_t t;
        pthread_create(&t, NULL, frees_later, NULL);
        CHECK(gr_wrlock(&rw) == 0 && gr_trywrlock(&rw) == 16 && gr_unlock(&rw) == 0);
        os_sleep_ns(20000000);
        gm_unlock(&m), pthread_join(t, NULL), sync_tried(tried);
        CHECK(tried[0] == 1 && tried[1] == 0 && tried[2] > 10000000);
    }
    sync_try_ns(0);
    // Timeouts, on both clocks.
    uint64_t t0 = os_monotonic_ns(), at = os_realtime_ns() + 30000000;
    struct timespec until = {(time_t)(at / 1000000000), (long)(at % 1000000000)};
    CHECK(gs_wait(&ping, &until) == 110);
    at = os_monotonic_ns() + 30000000;
    until = (struct timespec){(time_t)(at / 1000000000), (long)(at % 1000000000)};
    GuestCond c = {.clock = LX_CLOCK_MONOTONIC};
    gm_lock(&m);
    CHECK(gc_wait(&c, &m, &until) == 110);
    CHECK(gm_trylock(&m) == 16);
    uint64_t took = os_monotonic_ns() - t0;
    CHECK(took > 55000000 && took < 500000000);
    puts("ok");
}
