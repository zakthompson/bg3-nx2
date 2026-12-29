// os.h on the Switch 2: the only file that calls the kernel directly.
#include "../os/os.h"
#include "../../runtime/src/translate.h"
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
int switch2_try_map(void *from, size_t size) {
    static uintptr_t to;
    if (!to) {
        virtmemLock();
        to = ((uintptr_t)virtmemFindCodeMemory(size + PIECE, SMALL_PAGE) + PIECE - 1) & ~(uintptr_t)(PIECE - 1);
        virtmemAddReservation((void *)to, size);
        virtmemUnlock();
    }
    const Result rc = map_image((void *)to, from, size, Perm_Rw);
    return (int)(R_FAILED(rc) ? rc : kaihenUnmapJitImage((void *)to, from, size));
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
    uint64_t sample_ticks, stuck_ticks; // the same for os_sample_threads and os_stuck_report
    uint64_t ticks, frame_ticks, most_ticks; // what it had used when switch2_busy_threads, os_thread_times and os_busiest_thread_ns last looked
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
extern const char _start[]; // the program's first instruction. __start__ is a fixed number in the linker's script: it stays 0 wherever the program is
uint64_t os_program_start(void) { return (uint64_t)(uintptr_t)_start; }
// Only for memory that nobody else can take away between asking and copying.
size_t os_read_other(uint64_t from, void *out, size_t size) {
    MemoryInfo m;
    u32 page;
    if (R_FAILED(svcQueryMemory(&m, &page, from)) || !(m.perm & Perm_R)) return 0;
    if (size > m.addr + m.size - from) size = m.addr + m.size - from;
    memcpy(out, (const void *)(uintptr_t)from, size);
    return size;
}
// The system takes the full pages of a buffer away from us while one of its services fills or reads it, and it does so when the service
// gets to the request: at any moment while the thread is in the call. A buffer on the stack is such a one, too (log 380: reading between
// asking and copying crashed). A held thread that is in no such call can't lose a page. Of one that is, only the page with the end of
// the stack is safe: a buffer lies above it and can't fill it.
static size_t copy_stack(const ThreadContext *c, uint64_t from, uint64_t *out) {
    size_t size = OS_STACK_WORDS * sizeof *out;
    const uint64_t call = (uint64_t)(uintptr_t)svcSendSyncRequest, with = (uint64_t)(uintptr_t)svcSendSyncRequestWithUserBuffer;
    if (!from || from & 7) return 0;
    if ((c->pc.x - call < 16 || c->pc.x - with < 16) && size > 0x1000 - (from & 0xfff)) size = 0x1000 - (from & 0xfff);
    return os_read_other(from, out, size) / sizeof *out;
}
void os_sample_threads(const char *always, uint64_t (*at)(const OsSample *s), void (*got)(void *to, const OsSample *s), void *to) {
    static uint64_t main_ticks, words[OS_STACK_WORDS];
    mutexLock(&g_threads); // until the end: so no stack goes, either
    for (Started *s = g_running;; s = s->older) {
        const Handle h = s ? s->t.handle : envGetMainThreadHandle();
        uint64_t *before = s ? &s->sample_ticks : &main_ticks;
        u64 all = 0;
        if (s != t_started && R_SUCCEEDED(svcGetInfo(&all, InfoType_ThreadTickCount, h, (u64)-1)) && (all != *before || (always && s && !strcmp(s->name, always)))) {
            OsSample one = {.name = !s ? "main" : s->name[0] ? s->name : "?", .waits = all == *before};
            *before = all;
            ThreadContext c;
            if (R_SUCCEEDED(svcSetThreadActivity(h, ThreadActivity_Paused))) {
                const Result rc = svcGetThreadContext3(&c, h);
                if (R_SUCCEEDED(rc)) {
                    one.pc = c.pc.x, one.x4 = c.cpu_gprs[4].x, one.sp = c.sp;
                    if (at) one.stack = words, one.words = copy_stack(&c, at(&one), words);
                }
                svcSetThreadActivity(h, ThreadActivity_Runnable);
                if (R_SUCCEEDED(rc)) got(to, &one);
            }
        }
        if (!s) break;
    }
    mutexUnlock(&g_threads);
}
// BG3_STACK_TEST=1: a thread reads a file into its own stack again and again and is sampled all the while, first as above, then as it
// was before: held only for its registers, and the stack copied afterwards.
static int g_test_goes;
static void test_reader(void *path) {
    uint8_t part[1 << 14];
    os_thread_name("StackTest");
    while (__atomic_load_n(&g_test_goes, __ATOMIC_ACQUIRE)) {
        const int f = open(path, O_RDONLY);
        if (f < 0) break;
        while (__atomic_load_n(&g_test_goes, __ATOMIC_ACQUIRE) && read(f, part, sizeof part) > 0) {}
        close(f);
    }
    __atomic_store_n(&g_test_goes, -1, __ATOMIC_RELEASE);
}
static uint64_t test_at(const OsSample *s) { return s->sp; }
static void test_got(void *to, const OsSample *s) {
    uint64_t *n = to;
    if (strcmp(s->name, "StackTest")) return;
    n[0]++, n[1] += s->words == OS_STACK_WORDS, n[2] += s->pc - (uint64_t)(uintptr_t)svcSendSyncRequest < 16;
}
void switch2_stack_test(const char *path) {
    static uint64_t words[OS_STACK_WORDS];
    g_test_goes = 1;
    if (os_thread_start(test_reader, (void *)(uintptr_t)path, 0x10000)) return;
    svcSleepThread(100000000);
    for (int way = 0; way < 2; way++) {
        fprintf(stderr, "[stack] %s\n", way ? "as before: copied after the thread runs again" : "copied while the thread is held");
        os_log_now();
        uint64_t n[3] = {0};
        for (const uint64_t t = os_monotonic_ns(); os_monotonic_ns() - t < 20000000000;) {
            if (!way) { os_sample_threads("StackTest", test_at, test_got, n); continue; }
            ThreadContext c;
            Result rc = 1;
            mutexLock(&g_threads);
            for (Started *s = g_running; s; s = s->older) if (!strcmp(s->name, "StackTest") && R_SUCCEEDED(svcSetThreadActivity(s->t.handle, ThreadActivity_Paused)))
                rc = svcGetThreadContext3(&c, s->t.handle), svcSetThreadActivity(s->t.handle, ThreadActivity_Runnable);
            mutexUnlock(&g_threads);
            if (R_SUCCEEDED(rc)) n[0]++, n[1] += os_read_other(c.sp, words, sizeof words) == sizeof words, n[2] += c.pc.x - (uint64_t)(uintptr_t)svcSendSyncRequest < 16;
        }
        fprintf(stderr, "[stack] %llu samples without a crash, %llu of them with the whole stack, %llu in a call of the system\n", (unsigned long long)n[0], (unsigned long long)n[1], (unsigned long long)n[2]);
        os_log_now();
    }
    __atomic_store_n(&g_test_goes, 0, __ATOMIC_RELEASE);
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
uint64_t os_busiest_thread_ns(void) {
    static uint64_t main_ticks;
    uint64_t most = 0;
    mutexLock(&g_threads);
    for (Started *s = g_running;; s = s->older) {
        u64 all = 0;
        uint64_t *before = s ? &s->most_ticks : &main_ticks;
        if (R_SUCCEEDED(svcGetInfo(&all, InfoType_ThreadTickCount, s ? s->t.handle : envGetMainThreadHandle(), (u64)-1))) {
            if (all - *before > most) most = all - *before;
            *before = all;
        }
        if (!s) break;
    }
    mutexUnlock(&g_threads);
    return armTicksToNs(most);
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
uint64_t os_thread_cpu_ns(void) {
    u64 ticks = 0;
    svcGetInfo(&ticks, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, (u64)-1);
    return armTicksToNs(ticks);
}
int os_thread_ahead(void) { return (int)svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2C); } // all others have 0x3B
int os_thread_cores(const char *name, uint32_t cores) {
    u32 mask = core_mask();
    for (int more = __builtin_popcount(mask) - (int)cores; cores && more > 0; more--) mask &= mask - 1; // without the first ones
    int n = 0;
    mutexLock(&g_threads);
    for (Started *s = g_running; s; s = s->older) if (!strcmp(s->name, name)) n += R_SUCCEEDED(svcSetThreadCoreMask(s->t.handle, -1, mask));
    mutexUnlock(&g_threads);
    return n;
}
int os_thread_prefer(const char *name, int on) {
    const s32 priority = on ? 0x3A : 0x3B;
    int n = 0;
    if (!strcmp(name, "main")) return R_SUCCEEDED(svcSetThreadPriority(envGetMainThreadHandle(), priority));
    mutexLock(&g_threads);
    for (Started *s = g_running; s; s = s->older) if (!strcmp(s->name, name)) n += R_SUCCEEDED(svcSetThreadPriority(s->t.handle, priority));
    mutexUnlock(&g_threads);
    return n;
}
static int g_stuck = -1;
void switch2_stuck_file(const char *path) { g_stuck = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666); }
static int game_calls(char *line, int n, size_t size, uint64_t at) { // the places in the game's code that stand on the stack there
    uint64_t words[128];
    const size_t have = !at || at & 7 ? 0 : os_read_other(at, words, sizeof words) / sizeof *words;
    for (size_t i = 0, shown = 0; i < have && shown < 20; i++)
        if (words[i] >= 0x140000000 && words[i] < 0x14a000000) n += snprintf(line + n, size - (size_t)n, " %llx", (unsigned long long)words[i]), shown++;
    return n;
}
// Any lock may be held by a thread that has stopped, so this waits for none: not for the log's, not for
// the list of threads, and not for the heap's (printing a number with a fraction allocates).
static void report(const char *why, int busy) { // busy: only threads that computed since the last time, and less of each
    static uint64_t main_ticks;
    static char line[4000];
    if (g_stuck < 0) return;
    int locked = 0;
    for (int i = 0; i < 50 && !(locked = mutexTryLock(&g_threads)); i++) svcSleepThread(1000000);
    int n = snprintf(line, sizeof line, "\n%llu ms: %s; the program is at %llx%s\n", (unsigned long long)os_monotonic_ns() / 1000000, why, (unsigned long long)os_program_start(),
                     locked ? "" : "; SOMEONE HOLDS THE LIST OF THREADS");
    write(g_stuck, line, (size_t)n);
    int left = 100;
    for (Started *s = g_running; left--; s = s->older) {
        const Handle h = s ? s->t.handle : envGetMainThreadHandle();
        uint64_t *before = s ? &s->stuck_ticks : &main_ticks;
        u64 all = 0;
        s32 priority = -1;
        svcGetInfo(&all, InfoType_ThreadTickCount, h, (u64)-1), svcGetThreadPriority(&priority, h);
        if (busy && (all == *before || s == t_started)) {
            if (!s) break;
            continue;
        }
        n = snprintf(line, sizeof line, "%-15s handle %x priority %x computed %llu us", !s ? "main" : s->name[0] ? s->name : "?", h, (unsigned)priority, (unsigned long long)armTicksToNs(all - *before) / 1000);
        *before = all;
        ThreadContext c;
        Result rc = 1;
        if (s != t_started && R_SUCCEEDED(svcSetThreadActivity(h, ThreadActivity_Paused))) rc = svcGetThreadContext3(&c, h), svcSetThreadActivity(h, ThreadActivity_Runnable);
        if (R_SUCCEEDED(rc)) {
            uint32_t word = 0;
            const size_t got = os_read_other(c.cpu_gprs[0].x & ~3ull, &word, sizeof word);
            n += snprintf(line + n, sizeof line - (size_t)n, " pc %lx lr %lx x0 %lx", c.pc.x, c.lr, c.cpu_gprs[0].x);
            if (got == sizeof word) n += snprintf(line + n, sizeof line - (size_t)n, " (holds %x)", word);
            n += snprintf(line + n, sizeof line - (size_t)n, " x1 %lx x2 %lx x4 %lx; from", c.cpu_gprs[1].x, c.cpu_gprs[2].x, c.cpu_gprs[4].x);
            uint64_t frame[2], at = c.fp;
            for (int i = 0; i < 8 && at && !(at & 7) && os_read_other(at, frame, sizeof frame) == sizeof frame; i++, at = frame[0])
                n += snprintf(line + n, sizeof line - (size_t)n, " %llx", (unsigned long long)frame[1]);
            n += snprintf(line + n, sizeof line - (size_t)n, "; the game's calls:");
            n = game_calls(line, n, sizeof line, c.cpu_gprs[4].x);
            if (busy) goto next;
            // A thread that sleeps in the kernel comes without its registers. What it waits for and the game's stack are on its own stack then.
            static uint64_t own[200];
            const size_t have = c.sp & 7 ? 0 : os_read_other(c.sp, own, sizeof own) / sizeof *own;
            line[n++] = '\n', write(g_stuck, line, (size_t)n), n = snprintf(line, sizeof line, "    own stack at %lx:", c.sp);
            for (size_t i = 0; i < have && i < 40; i++) {
                n += snprintf(line + n, sizeof line - (size_t)n, " %llx", (unsigned long long)own[i]);
                if (own[i] > 0x10000 && os_read_other(own[i] & ~3ull, &word, sizeof word) == sizeof word) n += snprintf(line + n, sizeof line - (size_t)n, "(%x)", word);
            }
            for (size_t i = 0, shown = 0; i < have && shown < 2; i++) {
                const int before_it = n;
                n += snprintf(line + n, sizeof line - (size_t)n, "\n    word %zu, %llx:", i, (unsigned long long)own[i]);
                const int title = n;
                if (own[i] > 0x10000) n = game_calls(line, n, sizeof line, own[i]);
                if (n > title + 24) shown++; else n = before_it; // two calls or more
            }
        }
    next:
        line[n++] = '\n';
        write(g_stuck, line, (size_t)n);
        if (!s) break;
    }
    if (!busy) fsync(g_stuck);
    if (locked) mutexUnlock(&g_threads);
}
void os_stuck_report(const char *why) { report(why, 0); }
void os_busy_report(const char *why) { report(why, 1); }
void os_yield(void) { svcSleepThread(YieldType_WithCoreMigration); }
void os_sleep_ns(uint64_t ns) { svcSleepThread(ns ? (s64)ns : YieldType_WithCoreMigration); }

// The system closes the program when it is asked to. Just ending would count as a crash and be shown as one; returning from
// main isn't possible while the game's threads run.
void os_exit(int code) {
    (void)code;
    switch2_clock_end();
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
void os_log_now(void) { switch2_log_flush(); }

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
    fprintf(stderr, "[memory] end\n");
}

// ---- The network, for save_sender.c. Once begun it stays: socketExit frees the memory it has lent to the system (2 MiB, so of the game's
// region) without waiting until the system has let go of it, and who gets that memory next would crash (BG3_NET_TEST=1 measures how long that takes).
#include <curl/curl.h>
#include <switch/services/bsd.h>
bool os_network(int on) {
    static bool ready;
    if (!on || ready) return true;
    const Result rc = socketInitializeDefault();
    if (R_FAILED(rc)) return fprintf(stderr, "[cloud] no network: 0x%x\n", rc), false;
    if (!(ready = !curl_global_init(CURL_GLOBAL_DEFAULT))) fprintf(stderr, "[cloud] curl doesn't start\n"); // tried again with the next save
    return ready;
}
// Makes the translation of the game, and says how long it takes and the file's SHA-256, to compare with one made on a computer.
void switch2_translate_test(const char *threads, const char *bin, const char *to) {
    uint8_t *part = malloc(8 << 20);
    for (const char *t = threads; part && t && *t; t = strchr(t, ',') ? strchr(t, ',') + 1 : NULL) {
        fprintf(stderr, "[translate] %llu MiB free\n", (unsigned long long)os_free_memory() >> 20);
        const int failed = bg3_translate(bin, to, atoi(t));
        fprintf(stderr, "[translate] %llu MiB free after it\n", (unsigned long long)os_free_memory() >> 20);
        switch2_log_flush();
        if (failed) break;
        const int f = open(to, O_RDONLY);
        Sha256Context sum;
        sha256ContextCreate(&sum);
        uint64_t size = 0;
        for (ssize_t n; f >= 0 && (n = read(f, part, 8 << 20)) > 0; size += (uint64_t)n) sha256ContextUpdate(&sum, part, (size_t)n);
        if (f >= 0) close(f);
        uint8_t is[32];
        char text[65];
        sha256ContextGetHash(&sum, is);
        for (int i = 0; i < 32; i++) snprintf(text + 2 * i, 3, "%02x", is[i]);
        fprintf(stderr, "[translate] %llu bytes, SHA-256 %s\n", (unsigned long long)size, text);
        switch2_log_flush();
    }
    free(part);
    remove(to);
}
void switch2_net_test(void) {
    enum { SIZE = 4 << 20 };
    u8 *own = aligned_alloc(0x1000, SIZE);
    for (int i = 0; own && i < 5; i++) {
        BsdInitConfig c = *bsdGetDefaultInitConfig();
        c.tmem_buffer = own, c.tmem_buffer_size = SIZE;
        const Result rc = bsdInitialize(&c, 3, BsdServiceType_User);
        MemoryInfo m = {0};
        u32 page;
        svcQueryMemory(&m, &page, (u64)own);
        const u32 during = m.perm;
        if (R_SUCCEEDED(rc)) bsdExit();
        const uint64_t t = os_monotonic_ns();
        int asked = 0;
        do svcQueryMemory(&m, &page, (u64)own), asked++; while ((m.perm & Perm_Rw) != Perm_Rw && os_monotonic_ns() - t < 1000000000);
        fprintf(stderr, "[net] test %d: 0x%x, access %u while lent; back to %u after %.3f ms, asked %d times\n", i, rc, during, m.perm, (double)(os_monotonic_ns() - t) / 1e6, asked);
        if ((m.perm & Perm_Rw) != Perm_Rw) return; // not to be touched any more
    }
    free(own);
}
