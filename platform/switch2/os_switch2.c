// os.h on the Switch 2: the only file that calls the kernel directly.
#include "../os/os.h"
#include "../os/linux_api.h"
#include "../os/pages.h"
#include "../os/sync.h"
#include "switch2.h"
#include <kaihen.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <switch2/memory/heap.h>

// ---- Memory. Large blocks start on a 2 MiB boundary, so that the kernel can map them with few translation entries.
enum { BLOCK = 2 << 20, SMALL_PAGE = 0x1000 };
// What the game's allocator wants its large blocks aligned to. If they aren't, it asks for more and gives the ends back,
// which this can't take.
enum { SEGMENT = 32 << 20 };
#define KERNEL_TIMED_OUT 0xea01 // module 1, description 117

// Maps heap pages at a chosen address. The heap can't be reached at its own address after this.
static Result map_image(void *to, void *from, size_t size, u32 permission) {
    KaihenJitImageRange all = {.offset = 0, .size = size, .permission = permission};
    armDCacheFlush(from, size);
    return kaihenMapJitImage(to, from, size, &all, 1);
}
static int map_fixed(uint64_t at, size_t size) {
    size_t lead = at & (BLOCK - 1); // the same place within a large block on both sides
    uint8_t *from = memalign(BLOCK, lead + size);
    if (!from) {
        fprintf(stderr, "[mem] no memory for %zu MiB at 0x%llx\n", size >> 20, (unsigned long long)at);
        return -1;
    }
    memset(from, 0, lead + size);
    Result rc = map_image((void *)at, from + lead, size, Perm_Rw);
    if (R_SUCCEEDED(rc)) return 0;
    fprintf(stderr, "[mem] couldn't map %zu MiB at 0x%llx: 0x%x\n", size >> 20, (unsigned long long)at, rc);
    free(from);
    return -1;
}
// If it fails half way, the first half stays: the program is about to end.
void *os_map_fixed(uint64_t at, size_t size, uint64_t hole_at, size_t hole) {
    size = (size + SMALL_PAGE - 1) & ~(size_t)(SMALL_PAGE - 1);
    if (!hole) hole_at = at + size;
    uint64_t after = hole_at + hole, end = at + size;
    virtmemLock();
    int bad = hole_at > at && map_fixed(at, hole_at - at);
    if (!bad && end > after) bad = map_fixed(after, end - after);
    if (!bad && hole) virtmemAddReservation((void *)hole_at, hole); // nothing else should be there either
    virtmemUnlock();
    return bad ? NULL : (void *)at;
}

int os_code_alloc(OsCode *c, size_t size) {
    size = (size + BLOCK - 1) & ~(size_t)(BLOCK - 1);
    void *from = memalign(BLOCK, size);
    if (!from) return -1;
    virtmemLock();
    uintptr_t to = (uintptr_t)virtmemFindCodeMemory(size + BLOCK, SMALL_PAGE);
    to = (to + BLOCK - 1) & ~(uintptr_t)(BLOCK - 1);
    c->priv = to ? virtmemAddReservation((void *)to, size) : NULL;
    virtmemUnlock();
    if (!c->priv) {
        free(from);
        return -1;
    }
    c->rw = from, c->exec = to, c->size = size;
    return 0;
}
int os_code_seal(OsCode *c) {
    virtmemLock();
    virtmemRemoveReservation(c->priv);
    Result rc = map_image((void *)c->exec, c->rw, c->size, Perm_Rx);
    virtmemUnlock();
    if (R_FAILED(rc)) {
        fprintf(stderr, "[mem] couldn't map the code: 0x%x\n", rc);
        return -1;
    }
    armICacheInvalidate((void *)c->exec, c->size);
    c->rw = NULL;
    return 0;
}
uint64_t os_total_memory(void) { return heapGetTotalSize(); }
uint64_t os_free_memory(void) { return heapGetFreeSize(); }

// The kernel gives out memory when it is asked for, not when it is first used, and has no protection for heap pages. So
// small ones come from pages.h, and of the others this keeps a list and gives one back when all of it has been unmapped.
typedef struct { uintptr_t at; size_t size, gone; } Block;
static Block *g_blocks;
static int g_count, g_space;
static Mutex g_lock;

static Block *find(uintptr_t at) {
    for (int i = 0; i < g_count; i++)
        if (at >= g_blocks[i].at && at - g_blocks[i].at < g_blocks[i].size) return &g_blocks[i];
    return NULL;
}
void *lx_mmap(void *at, size_t len, int prot, int flags, int fd, int64_t off) {
    (void)prot;
    len = (len + SMALL_PAGE - 1) & ~(size_t)(SMALL_PAGE - 1);
    if (!len) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    uint8_t *p = NULL;
    mutexLock(&g_lock);
    if (flags & (MAP_FIXED | MAP_FIXED_NOREPLACE)) {
        Block *b = find((uintptr_t)at);
        if (b && !(flags & MAP_FIXED_NOREPLACE) && (uintptr_t)at + len <= b->at + b->size) {
            p = at; // over part of its own
            b->gone -= b->gone < len ? b->gone : len;
        } else if (!b && !(flags & MAP_FIXED_NOREPLACE) && pages_owns(at, len)) p = at;
    } else if (len <= PAGES_MOST) {
        p = pages_alloc(len);
    } else if ((p = memalign(len >= SEGMENT ? SEGMENT : len >= BLOCK ? BLOCK : SMALL_PAGE, len))) {
        if (g_count == g_space) {
            int space = g_space ? g_space * 2 : 256;
            Block *more = realloc(g_blocks, (size_t)space * sizeof *more);
            if (more) g_blocks = more, g_space = space;
        }
        if (g_count < g_space) g_blocks[g_count++] = (Block){(uintptr_t)p, len, 0};
        else free(p), p = NULL;
    }
    mutexUnlock(&g_lock);
    if (!p) {
        fprintf(stderr, "[mem] mmap(%p, %zu KiB, flags 0x%x) failed; %llu MiB free\n", at, len >> 10, flags, (unsigned long long)os_free_memory() >> 20);
        errno = ENOMEM;
        return MAP_FAILED;
    }
    memset(p, 0, len);
    if (!(flags & MAP_ANONYMOUS)) {
        // A private copy of the file. Changes to a shared one aren't written back; the game has none that need it.
        for (size_t done = 0; done < len;) {
            ssize_t n = lx_pread(fd, p + done, len - done, off + (int64_t)done);
            if (n <= 0) break;
            done += (size_t)n;
        }
    }
    return p;
}
int lx_munmap(void *at, size_t len) {
    len = (len + SMALL_PAGE - 1) & ~(size_t)(SMALL_PAGE - 1);
    if (pages_free(at, len)) return 0;
    void *give = NULL;
    mutexLock(&g_lock);
    Block *b = find((uintptr_t)at);
    if (b && (b->gone += len) >= b->size) {
        give = (void *)b->at;
        *b = g_blocks[--g_count];
    }
    mutexUnlock(&g_lock);
    free(give);
    return 0;
}
int lx_mprotect(void *at, size_t len, int prot) { (void)at, (void)len, (void)prot; return 0; }
int lx_madvise(void *at, size_t len, int advice) {
    if (advice == MADV_DONTNEED) memset(at, 0, len); // it must read as zero afterwards
    return 0;
}

// ---- Waiting
int os_futex_wait(uint32_t *word, uint32_t expected, int64_t timeout_ns) {
    Result rc = svcWaitForAddress(word, ArbitrationType_WaitIfEqual, (s32)expected, timeout_ns < 0 ? -1 : timeout_ns);
    return rc == KERNEL_TIMED_OUT ? OS_TIMED_OUT : 0;
}
void os_futex_wake(uint32_t *word, int count) { svcSignalToAddress(word, SignalType_Signal, 0, count == INT32_MAX ? -1 : count); }

// ---- Threads
typedef struct Started {
    Thread t;
    void (*fn)(void *);
    void *arg;
    struct Started *next;
} Started;
static Started *g_ended; // threads that have finished, or are about to; guarded by g_threads
static Mutex g_threads;
static __thread Started *t_started;

static u32 core_mask(void) {
    static u32 mask;
    if (!mask) {
        u64 v = 0;
        svcGetInfo(&v, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
        mask = v ? (u32)v : 7;
    }
    return mask;
}
int switch2_core_idle(int core, uint64_t *ticks) {
    if (!(core_mask() >> core & 1)) return 0;
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, core, 1u << core); // the kernel only tells about the core one is on
    u64 v = 0;
    Result rc = svcGetInfo(&v, InfoType_IdleTickCount, INVALID_HANDLE, (u64)-1);
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, -1, core_mask());
    *ticks = v;
    return R_SUCCEEDED(rc);
}
int os_cpu_count(void) { return __builtin_popcount(core_mask()); }
int os_tid(void) {
    static uint32_t next = 1000;
    static __thread int tid;
    if (!tid) tid = (int)__atomic_fetch_add(&next, 1, __ATOMIC_RELAXED);
    return tid;
}
void os_thread_exit(void) {
    Started *s = t_started;
    if (s) {
        mutexLock(&g_threads);
        s->next = g_ended;
        g_ended = s;
        mutexUnlock(&g_threads);
    }
    threadExit();
}
static void entry(void *p) {
    t_started = p;
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, -1, core_mask());
    t_started->fn(t_started->arg);
    os_thread_exit();
}
static void clean_up(void) {
    mutexLock(&g_threads);
    Started *s = g_ended;
    g_ended = NULL;
    mutexUnlock(&g_threads);
    while (s) {
        Started *next = s->next;
        threadWaitForExit(&s->t);
        threadClose(&s->t);
        free(s);
        s = next;
    }
}
int os_thread_start(void (*fn)(void *), void *arg, size_t host_stack) {
    clean_up();
    Started *s = calloc(1, sizeof *s);
    if (!s) return -1;
    s->fn = fn, s->arg = arg;
    // 0x3B is the priority at which threads on one core take turns, as the game expects.
    Result rc = threadCreate(&s->t, entry, s, NULL, host_stack, 0x3B, -2);
    if (R_SUCCEEDED(rc) && R_FAILED(rc = threadStart(&s->t))) threadClose(&s->t);
    if (R_FAILED(rc)) {
        fprintf(stderr, "[thread] couldn't start one: 0x%x\n", rc);
        free(s);
        return -1;
    }
    return 0;
}
void os_thread_name(const char *name) { (void)name; }
void os_yield(void) { svcSleepThread(YieldType_WithCoreMigration); }
void os_sleep_ns(uint64_t ns) { svcSleepThread(ns ? (s64)ns : YieldType_WithCoreMigration); }

// ---- Clocks and the rest
uint64_t os_monotonic_ns(void) { return armTicksToNs(armGetSystemTick()); }
uint64_t os_realtime_ns(void) {
    static uint64_t offset; // the clock service has whole seconds only, so ask it once
    uint64_t o = __atomic_load_n(&offset, __ATOMIC_RELAXED);
    if (!o) {
        u64 now = 0;
        if (R_FAILED(timeGetCurrentTime(TimeType_Default, &now))) now = 1766534400;
        o = now * 1000000000 - os_monotonic_ns();
        __atomic_store_n(&offset, o, __ATOMIC_RELAXED);
    }
    return o + os_monotonic_ns();
}
void os_random(void *out, size_t size) { randomGet(out, size); }
