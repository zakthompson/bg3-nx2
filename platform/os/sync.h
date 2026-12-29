// The game's own pthread and semaphore objects, used in place. All of them work from zeroed memory, as glibc's static
// initialisers require, and none needs memory of its own. Functions return Linux error numbers.
#ifndef BG3_SYNC_H
#define BG3_SYNC_H
#include <stddef.h>
#include <stdint.h>
#include <time.h>

// glibc's sizes: 40, 48, 56 and 32 bytes. `kind` is where glibc's initialisers put it.
typedef struct { uint32_t state, owner, count, pad; int32_t kind; uint32_t rest[5]; } GuestMutex;
// Two counts share a word so that waking someone never has to look at an object its owner may already have freed.
typedef struct { union { uint64_t both; struct { uint32_t waiters, seq; }; }; int32_t clock; uint32_t rest[9]; } GuestCond;
typedef struct { uint32_t state, rest[13]; } GuestRwlock;
typedef struct { union { uint64_t both; struct { uint32_t value, waiters; }; }; uint32_t rest[6]; } GuestSem;
_Static_assert(sizeof(GuestMutex) == 40 && offsetof(GuestMutex, kind) == 16, "pthread_mutex_t");
_Static_assert(sizeof(GuestCond) == 48, "pthread_cond_t");
_Static_assert(sizeof(GuestRwlock) == 56, "pthread_rwlock_t");
_Static_assert(sizeof(GuestSem) == 32, "sem_t");

enum { GM_NORMAL, GM_RECURSIVE, GM_ERRORCHECK, GM_ADAPTIVE };
enum { LX_CLOCK_REALTIME, LX_CLOCK_MONOTONIC };

// `until` is absolute, on `clock`; NULL means forever.
void sync_try_ns(uint32_t ns); // how long mutexes and read-write locks are tried for before a thread sleeps; 0: a hundred times
void sync_tried(uint64_t to[3]); // since the last call: how many were taken, how many of these were got without sleeping, ns until they were got
int gm_lock(GuestMutex *m);
int gm_timedlock(GuestMutex *m, const struct timespec *until);
int gm_trylock(GuestMutex *m);
int gm_unlock(GuestMutex *m);
int gc_wait(GuestCond *c, GuestMutex *m, const struct timespec *until);
int gc_signal(GuestCond *c);
int gc_broadcast(GuestCond *c);
int gr_rdlock(GuestRwlock *r);
int gr_tryrdlock(GuestRwlock *r);
int gr_wrlock(GuestRwlock *r);
int gr_trywrlock(GuestRwlock *r);
int gr_unlock(GuestRwlock *r);
int gs_wait(GuestSem *s, const struct timespec *until);
int gs_trywait(GuestSem *s);
int gs_post(GuestSem *s);

// Nanoseconds from now until `until`, at least 0; -1 when `until` is NULL.
int64_t lx_until_ns(const struct timespec *until, int clock);
#endif
