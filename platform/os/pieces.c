#include "pieces.h"
#include "os.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { PAGE_SIZE_ = 0x1000, PER_PIECE = PIECE / PAGE_SIZE_ };
typedef struct {
    uint64_t used[PER_PIECE / 64]; // which of its pages were announced
    uint16_t count;
    uint16_t mapped;               // pages of it that belong to a range and haven't been unmapped
    uint8_t taken, backed;         // taken: the addresses belong to a range
} Piece;
static uint8_t *g_from;
static size_t g_count, g_taken, g_reserved, g_pages, g_told; // g_pages: announced ones
static Piece *g_piece;
static PiecesHow g_how;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

int pieces_start(void *range, size_t size, PiecesHow how) {
    if (!range || (uintptr_t)range % PIECES_ALIGN || !(g_piece = calloc(size / PIECE, sizeof *g_piece))) return -1;
    g_count = size / PIECE, g_how = how, g_taken = g_reserved = 0;
    __atomic_store_n(&g_from, range, __ATOMIC_RELEASE);
    return 0;
}
int pieces_wanted(void) {
    const char *v = getenv("BG3_PIECES");
    return v && atoi(v) == 1;
}
int pieces_on(void) { return __atomic_load_n(&g_from, __ATOMIC_ACQUIRE) != NULL; }
int pieces_owns(const void *at) {
    const uint8_t *from = __atomic_load_n(&g_from, __ATOMIC_ACQUIRE);
    return from && (const uint8_t *)at >= from && (size_t)((const uint8_t *)at - from) < g_count * PIECE;
}
size_t pieces_taken(void) { return __atomic_load_n(&g_taken, __ATOMIC_RELAXED); }
size_t pieces_reserved(void) { return __atomic_load_n(&g_reserved, __ATOMIC_RELAXED); }

static void drop(size_t i) {
    Piece *p = &g_piece[i];
    g_pages -= p->count;
    if (p->backed) g_how.unback(g_from + i * PIECE, PIECE), __atomic_fetch_sub(&g_taken, PIECE, __ATOMIC_RELAXED);
    memset(p->used, 0, sizeof p->used);
    p->count = 0, p->backed = 0;
}
static void release(size_t i) {
    drop(i), g_piece[i].taken = 0, g_piece[i].mapped = 0;
    __atomic_fetch_sub(&g_reserved, PIECE, __ATOMIC_RELAXED);
}
// Pages from..to of piece i, announced (on) or given back.
static int change(size_t i, size_t from, size_t to, int on) {
    Piece *p = &g_piece[i];
    uint8_t *at = g_from + i * PIECE;
    if (on && !p->backed) {
        if (g_how.back(at, PIECE)) return -1;
        p->backed = 1, __atomic_fetch_add(&g_taken, PIECE, __ATOMIC_RELAXED);
    }
    if (!on && !p->backed) return 0;
    for (size_t k = from; k < to; k++) {
        const uint64_t bit = 1ull << (k % 64);
        if (!(p->used[k / 64] & bit) == !on) continue;
        p->used[k / 64] ^= bit;
        if (on) p->count++, g_pages++;
        else p->count--, g_pages--, memset(at + k * PAGE_SIZE_, 0, PAGE_SIZE_);
    }
    if (!p->count) drop(i);
    return 0;
}
// Says how much there is whenever it has changed by 256 MiB. Not under the lock.
static void tell(void) {
    static size_t step; // BG3_PIECES_TELL=<MiB>: more often, to follow slow growth
    if (!step) { const char *v = getenv("BG3_PIECES_TELL"); step = (size_t)(v && atoi(v) > 0 ? atoi(v) : 256) << 20; }
    const size_t now = pieces_taken(), told = __atomic_load_n(&g_told, __ATOMIC_RELAXED);
    if (now < told + step && now + step > told) return;
    __atomic_store_n(&g_told, now, __ATOMIC_RELAXED);
    fprintf(stderr, "[mem] in pieces: %zu MiB, of which %zu announced; %zu MiB of addresses\n", now >> 20, __atomic_load_n(&g_pages, __ATOMIC_RELAXED) >> 8, pieces_reserved() >> 20);
}
// The game doesn't expect to get no memory and may crash next, so this has to be on the card before.
static void tell_refused(size_t size) {
    static size_t times;
    const size_t n = __atomic_add_fetch(&times, 1, __ATOMIC_RELAXED);
    if (n & (n - 1)) return;
    fprintf(stderr, "[mem] in pieces: no room for %zu KiB of the game's (%zu times)\n", size >> 10, n);
    os_log_now();
}
// Announcing takes in every page that is touched, giving back only whole ones.
static int range(void *start, size_t size, int on) {
    size_t a = (size_t)((uint8_t *)start - g_from), b = a + size;
    a = on ? a / PAGE_SIZE_ : (a + PAGE_SIZE_ - 1) / PAGE_SIZE_, b = on ? (b + PAGE_SIZE_ - 1) / PAGE_SIZE_ : b / PAGE_SIZE_;
    if (b > g_count * PER_PIECE) return -1;
    while (a < b) {
        const size_t i = a / PER_PIECE, end = (i + 1) * PER_PIECE < b ? (i + 1) * PER_PIECE : b;
        if (!g_piece[i].taken || change(i, a % PER_PIECE, end - i * PER_PIECE, on)) return -1;
        a = end;
    }
    return 0;
}
int pieces_ahead(size_t size, int usable) { return !usable && size >= (size_t)1 << 30 && !(size & (size - 1)); } // a whole power of two, not to be used yet
int pieces_too_large(size_t size, int usable) {
    if (!pieces_ahead(size, usable)) return 0;
    static size_t times;
    const size_t n = __atomic_add_fetch(&times, 1, __ATOMIC_RELAXED);
    if (!(n & (n - 1))) fprintf(stderr, "[mem] a range of %zu MiB refused, so that the game asks for less (%zu times); %zu of %zu MiB of addresses\n", size >> 20, n, pieces_reserved() >> 20, g_count * PIECE >> 20);
    return 1;
}
void *pieces_map(size_t size, int usable) {
    const size_t n = (size + PIECE - 1) / PIECE, step = PIECES_ALIGN / PIECE;
    if (!n || n > g_count) return NULL;
    void *p = NULL;
    pthread_mutex_lock(&g_lock);
    for (size_t i = 0; i + n <= g_count && !p;) {
        size_t k = n;
        while (k && !g_piece[i + k - 1].taken) k--; // from the end, to get past what is in the way at once
        if (k) {
            i = (i + k + step - 1) / step * step;
            continue;
        }
        // The game's allocator can't cope with an address that never gets memory: it asks for new ranges until none are left.
        if (g_how.is_free && !g_how.is_free(g_from + i * PIECE, n * PIECE)) {
            i += step;
            continue;
        }
        const size_t pages = (size + PAGE_SIZE_ - 1) / PAGE_SIZE_;
        for (k = 0; k < n; k++) g_piece[i + k].taken = 1, g_piece[i + k].mapped = (uint16_t)(k + 1 < n ? PER_PIECE : pages - k * PER_PIECE);
        p = g_from + i * PIECE;
        __atomic_fetch_add(&g_reserved, n * PIECE, __ATOMIC_RELAXED);
        if (usable && range(p, size, 1)) {
            for (k = 0; k < n; k++) release(i + k);
            p = NULL;
            break;
        }
    }
    pthread_mutex_unlock(&g_lock);
    if (!p) tell_refused(size);
    // The game's allocator asks for ever larger ranges, one more with each load of a save; whether the addresses last is to be seen in the log
    static size_t least_told = (size_t)4 << 30;
    const size_t all = pieces_reserved(), told = __atomic_load_n(&least_told, __ATOMIC_RELAXED);
    if (all > told + ((size_t)1 << 30)) {
        __atomic_store_n(&least_told, all, __ATOMIC_RELAXED);
        fprintf(stderr, "[mem] %zu of %zu MiB of addresses, the last for %zu KiB\n", all >> 20, g_count * PIECE >> 20, size >> 10);
    }
    if (size >= (size_t)512 << 20) fprintf(stderr, "[mem] a range of %zu MiB: %s; %zu of %zu MiB of addresses\n", size >> 20, p ? "given" : "refused", pieces_reserved() >> 20, g_count * PIECE >> 20);
    tell();
    return p;
}
void pieces_unmap(void *at, size_t size) {
    pthread_mutex_lock(&g_lock);
    size_t a = (size_t)((uint8_t *)at - g_from) / PAGE_SIZE_;
    const size_t b = a + (size + PAGE_SIZE_ - 1) / PAGE_SIZE_;
    while (a < b && a < g_count * PER_PIECE) {
        const size_t i = a / PER_PIECE, end = (i + 1) * PER_PIECE < b ? (i + 1) * PER_PIECE : b;
        Piece *p = &g_piece[i];
        if (p->taken) { // the addresses are free again when nothing of the piece is mapped any more
            p->mapped = end - a < p->mapped ? (uint16_t)(p->mapped - (end - a)) : 0;
            if (p->mapped) change(i, a % PER_PIECE, end - i * PER_PIECE, 0);
            else release(i);
        }
        a = end;
    }
    pthread_mutex_unlock(&g_lock);
}
int pieces_use(void *at, size_t size) {
    pthread_mutex_lock(&g_lock);
    const int r = size ? range(at, size, 1) : 0;
    pthread_mutex_unlock(&g_lock);
    if (r) tell_refused(size);
    tell();
    return r;
}
void pieces_give_back(void *at, size_t size) {
    pthread_mutex_lock(&g_lock);
    if (size >= PAGE_SIZE_) range(at, size, 0);
    pthread_mutex_unlock(&g_lock);
    tell();
}
int pieces_protect(void *at, size_t size, int prot) { return prot ? pieces_use(at, size) : 0; } // no access: what is there stays
int pieces_advise(void *at, size_t size, int advice) {
    enum { DONT_NEED = 4 };
    if (advice == DONT_NEED) pieces_give_back(at, size);
    return 0;
}
int pieces_replace(void *at, size_t size, int prot) {
    pieces_give_back(at, size);
    return pieces_protect(at, size, prot);
}
// For every piece with memory: its address, which of its pages were announced, and what is in it. The threads go on meanwhile.
int pieces_snapshot(int file) {
    for (size_t i = 0; pieces_on() && i < g_count; i++) {
        if (!g_piece[i].backed) continue;
        const uint64_t at = (uintptr_t)g_from + i * PIECE;
        if (write(file, &at, sizeof at) != sizeof at || write(file, g_piece[i].used, sizeof g_piece[i].used) != sizeof g_piece[i].used
            || write(file, (void *)(uintptr_t)at, PIECE) != PIECE) return -1;
    }
    return 0;
}
void pieces_each(void (*one)(void *at, void *with), void *with) {
    pthread_mutex_lock(&g_lock);
    for (size_t i = 0; i < g_count; i++)
        if (g_piece[i].backed) one(g_from + i * PIECE, with);
    pthread_mutex_unlock(&g_lock);
}
uint8_t *pieces_from(void) { return g_from; }
