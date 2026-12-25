// os.h on the Switch 2: the only file that calls the kernel directly.
#include "../os/os.h"
#include "../os/blocks.h"
#include "../os/linux_api.h"
#include "../os/pieces.h"
#include "../os/pages.h"
#include "../os/place.h"
#include "../os/sync.h"
#include "switch2.h"
#include <fcntl.h>
#include <kaihen.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <switch2/memory/heap.h>
#include <unistd.h>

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
// The kernel places its regions at random when a process starts, and lets nobody map anything into two of them. The process is
// the homebrew menu's, so starting the program again changes nothing. The numbers without a name are of regions that the
// system's own loader avoids, too.
static const struct { const char *name; u32 at, size; } g_region[] = {
    {"alias", InfoType_AliasRegionAddress, InfoType_AliasRegionSize}, {"heap", InfoType_HeapRegionAddress, InfoType_HeapRegionSize},
    {"stack", InfoType_StackRegionAddress, InfoType_StackRegionSize}, {"0x25", 0x25, 0x26}, {"0x1d", 0x1d, 0x1e}};
enum { REGIONS = sizeof g_region / sizeof *g_region };
static int get_regions(PlaceRegion *r, int first, int last, int tell) {
    int n = 0;
    for (int i = first; i < last; i++) {
        u64 at = 0, size = 0;
        if (R_FAILED(svcGetInfo(&at, g_region[i].at, CUR_PROCESS_HANDLE, 0)) || R_FAILED(svcGetInfo(&size, g_region[i].size, CUR_PROCESS_HANDLE, 0)) || !size) continue;
        if (tell) fprintf(stderr, "[mem] %s region: 0x%lx, %lu MiB\n", g_region[i].name, at, size >> 20);
        r[n++] = (PlaceRegion){at, size};
    }
    return n;
}
static int is_free(uint64_t at, uint64_t size) {
    MemoryInfo m;
    u32 page;
    return R_SUCCEEDED(svcQueryMemory(&m, &page, at)) && m.type == MemType_Unmapped && at + size <= m.addr + m.size;
}
uint64_t os_free_place(uint64_t at, size_t size) {
    PlaceRegion r[REGIONS];
    u64 begin = 0, all = 0;
    svcGetInfo(&begin, InfoType_AslrRegionAddress, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&all, InfoType_AslrRegionSize, CUR_PROCESS_HANDLE, 0);
    virtmemLock();
    // Only the first two are closed to us. The others are avoided when there is a choice, but are no reason to leave the usual place.
    get_regions(r, 0, REGIONS, 1);
    uint64_t found = place_find(at, size, at + size, r, get_regions(r, 0, 2, 0), is_free);
    if (!found) found = place_find(at, size, begin + all, r, get_regions(r, 0, REGIONS, 0), is_free);
    if (found) virtmemAddReservation((void *)found, size); // for good: nothing else gets in between
    virtmemUnlock();
    return found;
}
static void print_place(uint64_t at) {
    MemoryInfo m;
    u32 page;
    if (R_SUCCEEDED(svcQueryMemory(&m, &page, at)))
        fprintf(stderr, "[mem] at the address: 0x%lx, %lu MiB, type 0x%x, attributes 0x%x\n", m.addr, m.size >> 20, m.type, m.attr);
}
static void print_range(uint64_t at, uint64_t size) { // what others have in it
    MemoryInfo m;
    u32 page;
    for (uint64_t p = at; p < at + size && R_SUCCEEDED(svcQueryMemory(&m, &page, p)) && m.size; p = m.addr + m.size)
        if (m.type != MemType_Unmapped) fprintf(stderr, "[mem] taken: 0x%lx, %lu KiB, type 0x%x, attributes 0x%x, permission 0x%x\n", m.addr, m.size >> 10, m.type, m.attr, m.perm);
}
void *os_map_fixed(uint64_t at, size_t size) {
    size = (size + SMALL_PAGE - 1) & ~(size_t)(SMALL_PAGE - 1);
    size_t lead = at & (BLOCK - 1); // the same place within a large block on both sides
    uint8_t *from = blocks_alloc(lead + size, BLOCK);
    if (!from) {
        fprintf(stderr, "[mem] no memory for %zu MiB at 0x%llx\n", size >> 20, (unsigned long long)at);
        return NULL;
    }
    memset(from, 0, lead + size);
    virtmemLock();
    Result rc = map_image((void *)at, from + lead, size, Perm_Rw);
    virtmemUnlock();
    if (R_SUCCEEDED(rc)) return (void *)at;
    fprintf(stderr, "[mem] couldn't map %zu MiB at 0x%llx: 0x%x\n", size >> 20, (unsigned long long)at, rc);
    print_place(at);
    blocks_free(from, lead + size);
    return NULL;
}

int os_code_alloc(OsCode *c, size_t size) {
    size = (size + BLOCK - 1) & ~(size_t)(BLOCK - 1);
    void *from = blocks_alloc(size, BLOCK);
    if (!from) return -1;
    virtmemLock();
    uintptr_t to = (uintptr_t)virtmemFindCodeMemory(size + BLOCK, SMALL_PAGE);
    to = (to + BLOCK - 1) & ~(uintptr_t)(BLOCK - 1);
    c->priv = to ? virtmemAddReservation((void *)to, size) : NULL;
    virtmemUnlock();
    if (!c->priv) {
        blocks_free(from, size);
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
// BG3_PIECES=1: addresses that get their memory in pieces, by mapping pages of the heap there as the game's image is.
enum { PIECES_SPACE = 32768 }; // MiB of addresses
static uint8_t *g_pieces;
static void *g_piece_from[PIECES_SPACE / 2];
static int piece_back(void *at, size_t size) {
    void *from = blocks_alloc(size, PIECE);
    if (!from) return -1;
    memset(from, 0, size);
    const Result rc = map_image(at, from, size, Perm_Rw);
    if (R_SUCCEEDED(rc)) {
        g_piece_from[(size_t)((uint8_t *)at - g_pieces) / PIECE] = from;
        return 0;
    }
    static int told;
    if (told++ < 5) {
        fprintf(stderr, "[mem] couldn't map a piece at %p: 0x%x\n", at, rc);
        print_range((uintptr_t)at, size);
    }
    blocks_free(from, size);
    return -1;
}
static void piece_unback(void *at, size_t size) {
    void *from = g_piece_from[(size_t)((uint8_t *)at - g_pieces) / PIECE];
    const Result rc = kaihenUnmapJitImage(at, from, size);
    if (R_SUCCEEDED(rc)) blocks_free(from, size);
    else fprintf(stderr, "[mem] couldn't unmap a piece at %p: 0x%x\n", at, rc); // its memory is lost
}
// The kernel puts some pages of its own (each thread's) wherever it likes; reserving addresses only keeps this program away.
static int piece_is_free(void *at, size_t size) {
    if (is_free((uintptr_t)at, size)) return 1;
    fprintf(stderr, "[mem] not all of %p, %zu MiB, is free\n", at, size >> 20);
    print_range((uintptr_t)at, size);
    return 0;
}
static void start_pieces(void) {
    if (!pieces_wanted()) return;
    const size_t size = (size_t)PIECES_SPACE << 20;
    virtmemLock();
    uintptr_t at = (uintptr_t)virtmemFindCodeMemory(size + PIECES_ALIGN, SMALL_PAGE);
    if (at) {
        at = (at + PIECES_ALIGN - 1) & ~(uintptr_t)(PIECES_ALIGN - 1);
        if (!virtmemAddReservation((void *)at, size)) at = 0;
    }
    virtmemUnlock();
    g_pieces = (uint8_t *)at;
    fprintf(stderr, "[mem] in pieces from 0x%lx: %s\n", at, at && !pieces_start(g_pieces, size, (PiecesHow){piece_back, piece_unback, piece_is_free}) ? "on" : "no room");
}
void *lx_mmap(void *at, size_t len, int prot, int flags, int fd, int64_t off) {
    len = (len + SMALL_PAGE - 1) & ~(size_t)(SMALL_PAGE - 1);
    if (!len) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, start_pieces);
    if (pieces_on() && flags & MAP_ANONYMOUS) {
        if (flags & MAP_FIXED && pieces_owns(at)) return pieces_replace(at, len, prot & 3) ? errno = ENOMEM, MAP_FAILED : at;
        void *in = !(flags & (MAP_FIXED | MAP_FIXED_NOREPLACE)) && len >= PIECES_LEAST ? pieces_map(len, prot & 3) : NULL;
        if (in) return in;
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
    } else if ((p = blocks_alloc(len, len >= SEGMENT ? SEGMENT : SMALL_PAGE))) {
        if (g_count == g_space) {
            int space = g_space ? g_space * 2 : 256;
            Block *more = realloc(g_blocks, (size_t)space * sizeof *more);
            if (more) g_blocks = more, g_space = space;
        }
        if (g_count < g_space) g_blocks[g_count++] = (Block){(uintptr_t)p, len, 0};
        else blocks_free(p, len), p = NULL;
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
    if (pieces_owns(at)) return pieces_unmap(at, len), 0;
    len = (len + SMALL_PAGE - 1) & ~(size_t)(SMALL_PAGE - 1);
    if (pages_free(at, len)) return 0;
    mutexLock(&g_lock);
    Block *b = find((uintptr_t)at);
    if (b && (b->gone += len) >= b->size) {
        blocks_free((void *)b->at, b->size);
        *b = g_blocks[--g_count];
    }
    mutexUnlock(&g_lock);
    return 0;
}
int lx_mprotect(void *at, size_t len, int prot) { return pieces_owns(at) ? pieces_protect(at, len, prot & 3) : 0; }
int lx_madvise(void *at, size_t len, int advice) {
    if (pieces_owns(at)) return pieces_advise(at, len, advice);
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
    char name[16];
    uint64_t sample_ticks; // the same for os_sample_threads
    uint64_t ticks, frame_ticks; // what it had used when switch2_busy_threads and os_thread_times last looked
    struct Started *newer, *older; // among the running ones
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
static Started *g_running; // the newest; under g_threads
static void running(Started *s, int is) {
    mutexLock(&g_threads);
    if (is) {
        if ((s->older = g_running)) g_running->newer = s;
        g_running = s;
    } else {
        if (s->older) s->older->newer = s->newer;
        *(s->newer ? &s->newer->older : &g_running) = s->older;
    }
    mutexUnlock(&g_threads);
}
extern const char __start__[];
uint64_t os_program_start(void) { return (uint64_t)(uintptr_t)__start__; }
// A thread is held for as long as it takes to read its registers. Nothing may be called in between that could wait for it.
size_t os_read_other(uint64_t from, void *out, size_t size) {
    MemoryInfo m;
    u32 page;
    if (R_FAILED(svcQueryMemory(&m, &page, from)) || !(m.perm & Perm_R)) return 0;
    if (size > m.addr + m.size - from) size = m.addr + m.size - from;
    memcpy(out, (const void *)(uintptr_t)from, size);
    return size;
}
void os_sample_threads(void (*got)(void *to, const char *name, uint64_t pc, uint64_t x4), void *to) {
    static uint64_t main_ticks;
    enum { MOST = 64 };
    struct { char name[16]; uint64_t pc, x4; } seen[MOST];
    int n = 0;
    mutexLock(&g_threads);
    for (Started *s = g_running; n < MOST; s = s->older) {
        const Handle h = s ? s->t.handle : envGetMainThreadHandle();
        uint64_t *before = s ? &s->sample_ticks : &main_ticks;
        u64 all = 0;
        if (s != t_started && R_SUCCEEDED(svcGetInfo(&all, InfoType_ThreadTickCount, h, (u64)-1)) && all != *before) {
            *before = all;
            ThreadContext c;
            if (R_SUCCEEDED(svcSetThreadActivity(h, ThreadActivity_Paused))) {
                const Result rc = svcGetThreadContext3(&c, h);
                svcSetThreadActivity(h, ThreadActivity_Runnable);
                if (R_SUCCEEDED(rc)) snprintf(seen[n].name, sizeof seen[n].name, "%s", !s ? "main" : s->name[0] ? s->name : "?"), seen[n].x4 = c.cpu_gprs[4].x, seen[n++].pc = c.pc.x;
            }
        }
        if (!s) break;
    }
    mutexUnlock(&g_threads);
    for (int i = 0; i < n; i++) got(to, seen[i].name, seen[i].pc, seen[i].x4);
}
// The threads that computed most since the last call, in milliseconds for each of `frames`.
void switch2_busy_threads(char *text, size_t size, double frames) {
    enum { MOST = 8 };
    static uint64_t main_ticks;
    struct { char name[16]; uint64_t ticks; } top[MOST + 1] = {{{0}, 0}};
    int count = 0;
    mutexLock(&g_threads);
    for (Started *s = g_running;; s = s->older) { // and at last the first thread, which nobody started
        u64 all = 0;
        uint64_t *before = s ? &s->ticks : &main_ticks;
        if (R_SUCCEEDED(svcGetInfo(&all, InfoType_ThreadTickCount, s ? s->t.handle : envGetMainThreadHandle(), (u64)-1))) {
            uint64_t used = all - *before;
            *before = all, count++;
            int i = MOST;
            for (; i > 0 && top[i - 1].ticks < used; i--) top[i] = top[i - 1];
            top[i].ticks = used;
            snprintf(top[i].name, sizeof top[i].name, "%s", !s ? "main" : s->name[0] ? s->name : "?");
        }
        if (!s) break;
    }
    mutexUnlock(&g_threads);
    int n = snprintf(text, size, "%d threads; ms per frame:", count);
    for (int i = 0; i < MOST && top[i].ticks && n < (int)size; i++)
        n += snprintf(text + n, size - (size_t)n, "%s %s %.1f", i ? "," : "", top[i].name, (double)armTicksToNs(top[i].ticks) / 1e6 / frames);
}
void os_thread_times(char *text, size_t size) { // for each frame, so with little work
    enum { MOST = 4 };
    static uint64_t main_ticks;
    struct { const Started *s; uint64_t ticks; } top[MOST + 1] = {{0}};
    size_t n = 0;
    mutexLock(&g_threads);
    for (Started *s = g_running;; s = s->older) {
        u64 all = 0;
        uint64_t *before = s ? &s->frame_ticks : &main_ticks;
        if (R_SUCCEEDED(svcGetInfo(&all, InfoType_ThreadTickCount, s ? s->t.handle : envGetMainThreadHandle(), (u64)-1))) {
            uint64_t used = all - *before;
            *before = all;
            int i = MOST;
            for (; i > 0 && top[i - 1].ticks < used; i--) top[i] = top[i - 1];
            top[i].s = s, top[i].ticks = used;
        }
        if (!s) break;
    }
    for (int i = 0; text && i < MOST && top[i].ticks && n < size; i++)
        n += (size_t)snprintf(text + n, size - n, " %s %.1f", !top[i].s ? "main" : top[i].s->name[0] ? top[i].s->name : "?", (double)armTicksToNs(top[i].ticks) / 1e6);
    mutexUnlock(&g_threads);
}
void os_thread_exit(void) {
    Started *s = t_started;
    if (s) {
        running(s, 0);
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
    if (R_SUCCEEDED(rc)) {
        running(s, 1); // before it can end
        if (R_FAILED(rc = threadStart(&s->t))) running(s, 0), threadClose(&s->t);
    }
    if (R_FAILED(rc)) {
        fprintf(stderr, "[thread] couldn't start one: 0x%x\n", rc);
        free(s);
        return -1;
    }
    return 0;
}
void os_thread_name_other(void *thread, const char *name) {
    mutexLock(&g_threads);
    Started *s = g_running;
    while (s && s != thread) s = s->older;
    if (s) snprintf(s->name, sizeof s->name, "%s", name);
    mutexUnlock(&g_threads);
}
void os_thread_name(const char *name) { os_thread_name_other(t_started, name); }
void *os_thread_self(void) { return t_started; }
void os_yield(void) { svcSleepThread(YieldType_WithCoreMigration); }
void os_sleep_ns(uint64_t ns) { svcSleepThread(ns ? (s64)ns : YieldType_WithCoreMigration); }

// The system closes the program when it is asked to. Just ending would count as a crash and be shown as one; returning from
// main isn't possible while the game's threads run.
void os_exit(int code) {
    (void)code;
    switch2_log_flush();
    appletUnlockExit();
    if (R_SUCCEEDED(serviceDispatch(appletGetServiceSession_SelfController(), 0))) svcSleepThread(10000000000); // ISelfController::Exit
    svcExitProcess();
    __builtin_unreachable();
}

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

// ---- Going on after an access to memory that isn't there: the way to keep what the game rarely uses out of memory (docs/ideas.md).
// The kernel sends a fault to the program's entry with x0: its kind, x1: x0 to x8, lr, sp, pc and where it was; the other
// registers are as they were, and one thread at a time is let in. If g_on_fault has put the memory there, the instruction is
// run again; if not, the library's own way follows, to the handler in main.c. Linked in place of it by --wrap.
int (*g_on_fault)(uintptr_t at);
__attribute__((used)) static int fault_is_ours(u32 kind, const u64 *frame) {
    int (*const on)(uintptr_t) = __atomic_load_n(&g_on_fault, __ATOMIC_ACQUIRE);
    return on && kind == ThreadExceptionDesc_Other && on((uintptr_t)frame[14]); // +0x70: the address
}
__asm__(".text\n.p2align 4\n.globl __wrap___libnx_exception_entry\n__wrap___libnx_exception_entry:\n"
        "cbz x1, 1f\n sub sp, sp, #0x2c0\n"
        "stp x0, x1, [sp]\n stp x9, x10, [sp, #0x10]\n stp x11, x12, [sp, #0x20]\n stp x13, x14, [sp, #0x30]\n stp x15, x16, [sp, #0x40]\n"
        "stp x17, x18, [sp, #0x50]\n mrs x2, fpsr\n mrs x3, fpcr\n stp x2, x3, [sp, #0x60]\n stp x29, x30, [sp, #0x70]\n add x2, sp, #0x80\n"
        "stp q0, q1, [x2]\n stp q2, q3, [x2, #0x20]\n stp q4, q5, [x2, #0x40]\n stp q6, q7, [x2, #0x60]\n"
        "stp q8, q9, [x2, #0x80]\n stp q10, q11, [x2, #0xa0]\n stp q12, q13, [x2, #0xc0]\n stp q14, q15, [x2, #0xe0]\n add x2, x2, #0x100\n"
        "stp q16, q17, [x2]\n stp q18, q19, [x2, #0x20]\n stp q20, q21, [x2, #0x40]\n stp q22, q23, [x2, #0x60]\n"
        "stp q24, q25, [x2, #0x80]\n stp q26, q27, [x2, #0xa0]\n stp q28, q29, [x2, #0xc0]\n stp q30, q31, [x2, #0xe0]\n"
        "bl fault_is_ours\n mov w8, w0\n"
        "add x2, sp, #0x80\n ldp q0, q1, [x2]\n ldp q2, q3, [x2, #0x20]\n ldp q4, q5, [x2, #0x40]\n ldp q6, q7, [x2, #0x60]\n"
        "ldp q8, q9, [x2, #0x80]\n ldp q10, q11, [x2, #0xa0]\n ldp q12, q13, [x2, #0xc0]\n ldp q14, q15, [x2, #0xe0]\n add x2, x2, #0x100\n"
        "ldp q16, q17, [x2]\n ldp q18, q19, [x2, #0x20]\n ldp q20, q21, [x2, #0x40]\n ldp q22, q23, [x2, #0x60]\n"
        "ldp q24, q25, [x2, #0x80]\n ldp q26, q27, [x2, #0xa0]\n ldp q28, q29, [x2, #0xc0]\n ldp q30, q31, [x2, #0xe0]\n"
        "ldp x2, x3, [sp, #0x60]\n msr fpsr, x2\n msr fpcr, x3\n ldp x29, x30, [sp, #0x70]\n"
        "ldp x17, x18, [sp, #0x50]\n ldp x15, x16, [sp, #0x40]\n ldp x13, x14, [sp, #0x30]\n ldp x11, x12, [sp, #0x20]\n ldp x9, x10, [sp, #0x10]\n"
        "ldp x0, x1, [sp]\n add sp, sp, #0x2c0\n cbz w8, 1f\n mov w0, wzr\n b svcReturnFromException\n"
        "1: b __real___libnx_exception_entry\n");

// ---- BG3_MEMORY_TEST=1: which ways there are to back a range of addresses with memory only where it is used. The game's own
// allocator reserves 64 MiB at a time and wants them aligned; today all of that is taken from the start.
static double ms_since(uint64_t t) { return (double)(os_monotonic_ns() - t) / 1e6; }
static void try_use(const char *how, uint8_t *p, size_t size, const char *file) {
    memset(p, 0x5a, size);
    const int fd = open(file, O_RDONLY); // the file service writes straight into it
    const ssize_t got = fd < 0 ? -1 : read(fd, p + SMALL_PAGE, SMALL_PAGE * 4);
    if (fd >= 0) close(fd);
    const uint32_t word = *(uint32_t *)(void *)p;
    const Result wait = svcWaitForAddress(p, ArbitrationType_WaitIfEqual, (s32)word, 1000), wake = svcSignalToAddress(p, SignalType_Signal, 0, 1);
    fprintf(stderr, "[memory] %s: written; file: %zd of %d bytes, changed: %s; wait 0x%x (0x%x is right), wake 0x%x\n", how, got, SMALL_PAGE * 4,
            memcmp(p + SMALL_PAGE, p, 64) ? "yes" : "no", wait, KERNEL_TIMED_OUT, wake);
}
static struct { uintptr_t at; void *from[256]; int faults; Result failed; } g_missing;
static int bring_back(uintptr_t at) {
    const size_t i = (at - g_missing.at) >> 16;
    if (at < g_missing.at || i >= 256 || !g_missing.from[i]) return 0;
    const Result rc = map_image((void *)(g_missing.at + (i << 16)), g_missing.from[i], 1 << 16, Perm_Rw);
    g_missing.faults++;
    if (R_FAILED(rc)) g_missing.failed = rc;
    return R_SUCCEEDED(rc);
}
// Loads from `at` with known values in all registers around it, and writes them down: x0 to x28, the zero flag (for x18), v0 to v31.
void load_among_known(uintptr_t at, u64 *x, u64 *q);
__asm__(".text\n.p2align 4\nload_among_known:\n"
        "stp x29, x30, [sp, #-0xc0]!\n stp x19, x20, [sp, #0x10]\n stp x21, x22, [sp, #0x20]\n stp x23, x24, [sp, #0x30]\n stp x25, x26, [sp, #0x40]\n"
        "stp x27, x28, [sp, #0x50]\n stp d8, d9, [sp, #0x60]\n stp d10, d11, [sp, #0x70]\n stp d12, d13, [sp, #0x80]\n stp d14, d15, [sp, #0x90]\n"
        "str x2, [sp, #0xa0]\n mov x19, x1\n"
        ".irp n,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,20,21,22,23,24,25,26,27,28\n mov x\\n, #(\\n * 257)\n .endr\n"
        ".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n movi v\\n\\().16b, #(\\n + 1)\n .endr\n"
        "cmp xzr, xzr\n ldr x0, [x0]\n str x0, [x19]\n"
        ".irp n,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,20,21,22,23,24,25,26,27,28\n str x\\n, [x19, #(\\n * 8)]\n .endr\n cset w0, eq\n str x0, [x19, #(18 * 8)]\n ldr x0, [sp, #0xa0]\n"
        ".irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n str q\\n, [x0], #16\n .endr\n"
        "ldp x19, x20, [sp, #0x10]\n ldp x21, x22, [sp, #0x20]\n ldp x23, x24, [sp, #0x30]\n ldp x25, x26, [sp, #0x40]\n ldp x27, x28, [sp, #0x50]\n"
        "ldp d8, d9, [sp, #0x60]\n ldp d10, d11, [sp, #0x70]\n ldp d12, d13, [sp, #0x80]\n ldp d14, d15, [sp, #0x90]\n ldp x29, x30, [sp], #0xc0\n ret\n");
static int registers_changed(uintptr_t at, u64 *got) {
    u64 x[29], q[64];
    load_among_known(at, x, q);
    int bad = x[18] != 1; // the flags
    *got = x[0];
    for (u64 i = 1; i < 29; i++) bad += i != 18 && i != 19 && x[i] != i * 257;
    for (int i = 0; i < 64; i++) bad += q[i] != (u64)(i / 2 + 1) * 0x0101010101010101ull;
    return bad;
}
static void *use_missing(void *from) { // another thread, at the same time
    u64 sum = 0;
    for (int i = (int)(intptr_t)from; i < 256; i += 2) sum += *(volatile u64 *)(g_missing.at + ((size_t)i << 16) + 64);
    return (void *)sum;
}
static void fault_test(void) {
    const size_t unit = 1 << 16, span = 256 * unit;
    virtmemLock();
    uintptr_t to = (uintptr_t)virtmemFindCodeMemory(span + BLOCK, SMALL_PAGE);
    to = (to + BLOCK - 1) & ~(uintptr_t)(BLOCK - 1);
    VirtmemReservation *held = to ? virtmemAddReservation((void *)to, span) : NULL;
    virtmemUnlock();
    if (!held) {
        fprintf(stderr, "[memory] faults: no room\n");
        return;
    }
    int n = 0;
    for (; n < 256 && (g_missing.from[n] = blocks_alloc(unit, unit)); n++)
        for (size_t k = 0; k < unit / 8; k++) ((u64 *)g_missing.from[n])[k] = (u64)n + 1;
    g_missing.at = to;
    fprintf(stderr, "[memory] faults: %d pieces are ready; if nothing follows, the program can't go on after one\n", n);
    switch2_log_flush();
    __atomic_store_n(&g_on_fault, bring_back, __ATOMIC_RELEASE);
    if (n == 256) {
        u64 got = 0;
        const int bad = registers_changed(to, &got);
        fprintf(stderr, "[memory] faults: went on; read %lu (1 is right), %d registers changed, map 0x%x\n", got, bad, g_missing.failed);
        switch2_log_flush();
        u64 sum = 0;
        uint64_t t = os_monotonic_ns();
        for (int i = 1; i < 128; i++) sum += *(volatile u64 *)(to + (size_t)i * unit);
        fprintf(stderr, "[memory] faults: %.1f us each, sum %lu (8255 is right)\n", ms_since(t) * 1000 / 127, sum);
        pthread_t a, b;
        void *ra = NULL, *rb = NULL;
        // both take the second half: everything else is there already
        t = os_monotonic_ns();
        if (!pthread_create(&a, NULL, use_missing, (void *)128) && !pthread_create(&b, NULL, use_missing, (void *)129)) {
            pthread_join(a, &ra), pthread_join(b, &rb);
            fprintf(stderr, "[memory] faults: two threads at once, %.1f us each, sum %lu (24640 is right), %d faults in all, map 0x%x\n", ms_since(t) * 1000 / 128,
                    (u64)ra + (u64)rb, g_missing.faults, g_missing.failed);
        }
    }
    __atomic_store_n(&g_on_fault, NULL, __ATOMIC_RELEASE);
    for (int i = 0; i < n; i++) {
        kaihenUnmapJitImage((void *)(to + (size_t)i * unit), g_missing.from[i], unit);
        blocks_free(g_missing.from[i], unit);
    }
    virtmemLock(), virtmemRemoveReservation(held), virtmemUnlock();
}
void switch2_memory_test(const char *file) {
    u64 total = 0, used = 0, alias = 0, alias_size = 0;
    Result rc = svcGetInfo(&total, InfoType_SystemResourceSizeTotal, CUR_PROCESS_HANDLE, 0), rc2 = svcGetInfo(&used, InfoType_SystemResourceSizeUsed, CUR_PROCESS_HANDLE, 0);
    fprintf(stderr, "[memory] system resource: %lu KiB (0x%x), %lu used (0x%x)\n", total >> 10, rc, used >> 10, rc2);

    // 1: new memory in the alias region. Only some processes may.
    svcGetInfo(&alias, InfoType_AliasRegionAddress, CUR_PROCESS_HANDLE, 0), svcGetInfo(&alias_size, InfoType_AliasRegionSize, CUR_PROCESS_HANDLE, 0);
    u64 at = (alias + alias_size / 2) & ~(u64)(BLOCK - 1);
    if (is_free(at, BLOCK)) {
        rc = svcMapPhysicalMemory((void *)at, BLOCK);
        fprintf(stderr, "[memory] physical: map 0x%x\n", rc);
        if (R_SUCCEEDED(rc)) {
            try_use("physical", (uint8_t *)at, BLOCK, file);
            fprintf(stderr, "[memory] physical: unmap half 0x%x, the rest 0x%x\n", svcUnmapPhysicalMemory((void *)at, BLOCK / 2), svcUnmapPhysicalMemory((void *)(at + BLOCK / 2), BLOCK / 2));
        }
    } else fprintf(stderr, "[memory] physical: the place isn't free\n");

    // 2: pages of the heap at another address, the way the game's image is mapped.
    static const struct { size_t piece; int count; } plan[] = {{BLOCK, 1500}, {256 << 10, 2000}, {64 << 10, 2000}};
    enum { MOST = 2000 };
    static void *from[MOST];
    for (size_t k = 0; k < sizeof plan / sizeof *plan; k++) {
        const size_t piece = plan[k].piece, span = piece * (size_t)plan[k].count;
        virtmemLock();
        uintptr_t to = (uintptr_t)virtmemFindCodeMemory(span + BLOCK, SMALL_PAGE);
        to = (to + BLOCK - 1) & ~(uintptr_t)(BLOCK - 1);
        VirtmemReservation *held = to ? virtmemAddReservation((void *)to, span) : NULL;
        virtmemUnlock();
        if (!held) {
            fprintf(stderr, "[memory] image, %zu KiB: no room\n", piece >> 10);
            continue;
        }
        int n = 0;
        rc = 0;
        uint64_t t = os_monotonic_ns();
        double spent = 0;
        while (n < plan[k].count && (from[n] = blocks_alloc(piece, piece))) {
            t = os_monotonic_ns();
            rc = map_image((void *)(to + (size_t)n * piece), from[n], piece, Perm_Rw);
            spent += ms_since(t);
            if (R_FAILED(rc)) { blocks_free(from[n], piece); break; }
            n++;
        }
        fprintf(stderr, "[memory] image, %zu KiB: %d of %d mapped, %.3f ms each, last 0x%x, %llu MiB free\n", piece >> 10, n, plan[k].count, n ? spent / n : 0, rc, (unsigned long long)os_free_memory() >> 20);
        if (n) try_use("image", (uint8_t *)to, piece, file);
        if (n > 1) try_use("image, last", (uint8_t *)to + (size_t)(n - 1) * piece, piece, file);
        int back = 0;
        Result first = 0;
        t = os_monotonic_ns();
        for (int i = n; i-- > 0;) {
            rc = kaihenUnmapJitImage((void *)(to + (size_t)i * piece), from[i], piece);
            if (R_SUCCEEDED(rc)) {
                back++;
                if (!i) fprintf(stderr, "[memory] image: what was written is %s in the heap again\n", *(uint8_t *)from[i] == 0x5a ? "there" : "not there");
                blocks_free(from[i], piece);
            } else if (!first) first = rc;
        }
        fprintf(stderr, "[memory] image, %zu KiB: %d of %d unmapped, %.3f ms each, first failure 0x%x\n", piece >> 10, back, n, n ? ms_since(t) / n : 0, first);
        virtmemLock(), virtmemRemoveReservation(held), virtmemUnlock();
    }
    // 3: does the program go on after a fault, if the memory is put there meanwhile? In pieces of 64 KiB, the way the game would
    // get back what it hasn't used for long.
    fault_test();
    fprintf(stderr, "[memory] end\n");
}
