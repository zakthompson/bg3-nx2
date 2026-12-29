// See archive_cache.h. The game needs it for two reasons:
//  - Virtual textures: for every small tile it reads the whole 1 MB block that the tile is in. A scene goes round and
//    round about 100 blocks and reads each of them up to 150 times: 15 GB for the main menu, of which 0.9 GB differ.
//  - It maps small files inside the archives one by one, 46,000 of them before the main menu, which here are reads.
#include "archive_cache.h"
#include "os.h"
#include "sync.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    SLOT = 1 << 20,
    PART = 128 << 10,
    ALL = (1 << (SLOT / PART)) - 1,
    BIG = 64 << 10,      // larger reads, except of textures' blocks, go straight to the file
    SLOTS = 160, FEW = 32,
};
// Below this much free memory it doesn't grow; below the second it gives memory back.
static const uint64_t KEEP_FREE = 768ull << 20, SHORT = 384ull << 20;

typedef struct {
    uint8_t *mem;
    int64_t at;      // in the file; a multiple of SLOT
    uint64_t used;   // when
    int file, users; // users: threads copying from it or filling it
    uint8_t have, filling, wanted; // wanted: which parts somebody has asked for, not only read ahead
} Slot;
static Slot g_slot[SLOTS];
static int g_count, g_most;
static uint64_t g_now, g_rand = 1;
static GuestMutex g_lock;
static GuestCond g_filled;
static struct { uint64_t asked, asked_bytes, reads, read_bytes, passed, passed_bytes, waited /* ns, of all threads */; } g_did;

static char *g_path[256];
static uint8_t g_blocks[256]; // whether this archive holds blocks of tiles
static int g_paths;
static uint64_t g_start; // when the first archive was opened

int archive_id(const char *path) {
    size_t n = strlen(path);
    if (n < 5 || strcmp(path + n - 4, ".pak")) return -1;
    gm_lock(&g_lock);
    int i = 0;
    while (i < g_paths && strcmp(g_path[i], path)) i++;
    if (i == g_paths) {
        if (i == 256 || !(g_path[i] = strdup(path))) i = -1;
        else {
            const char *name = strrchr(path, '/');
            g_blocks[i] = !strncmp(name ? name + 1 : path, "VirtualTextures", 15);
            if (!g_paths++) g_start = os_monotonic_ns();
        }
    }
    gm_unlock(&g_lock);
    return i;
}

size_t archive_cache_taken(void) { return (size_t)__atomic_load_n(&g_count, __ATOMIC_RELAXED) * SLOT; }

static Slot *find(int file, int64_t at) {
    for (int i = 0; i < g_count; i++)
        if (g_slot[i].at == at && g_slot[i].file == file) return &g_slot[i];
    return NULL;
}
// The older of two at random. Always taking the oldest finds nothing any more once a round is longer than the cache.
static Slot *victim(void) {
    Slot *v = NULL;
    for (int tries = 0, seen = 0; tries < 64 && seen < 2; tries++) {
        g_rand = g_rand * 6364136223846793005ull + 1442695040888963407ull;
        Slot *s = &g_slot[(g_rand >> 33) % (uint64_t)g_count];
        if (s->users) continue;
        seen++;
        if (!v || s->used < v->used) v = s;
    }
    return v;
}
// A slot for this place, empty; NULL if all are in use.
static Slot *take(int file, int64_t at) {
    uint64_t left = os_free_memory();
    Slot *s = NULL;
    if (!g_most) g_most = getenv("BG3_CACHE_MB") ? 1 + atoi(getenv("BG3_CACHE_MB")) : 1 + SLOTS; // for experiments; 0: none
    if (g_count < g_most - 1 && g_count < SLOTS && (g_count < FEW || left > KEEP_FREE)) {
        uint8_t *mem = malloc(SLOT);
        if (mem) (s = &g_slot[g_count++])->mem = mem;
    }
    if (!s && g_count) s = victim();
    if (s && left < SHORT && g_count > FEW) { // one less: the last one moves to where another was
        Slot *last = &g_slot[g_count - 1];
        if (s != last && !last->users) {
            free(s->mem);
            *s = *last;
            memset(last, 0, sizeof *last);
            g_count--;
            s = victim();
        }
    }
    if (s) s->file = file, s->at = at, s->have = s->wanted = 0;
    return s;
}

static ssize_t timed(ArchiveRead from, void *file, void *buf, size_t n, int64_t off) {
    const uint64_t t = os_monotonic_ns();
    const ssize_t r = from(file, buf, n, off);
    __atomic_fetch_add(&g_did.waited, os_monotonic_ns() - t, __ATOMIC_RELAXED);
    return r;
}

// Somebody goes through a large file in small steps, as the game does with textures, 64 KB at a time. Every read from the card takes a third of
// a millisecond before the first byte comes, so from the third part in a row on the rest of the slot is taken along: a conversation in Act 3
// had its textures about 1.8 s sooner (logs 422, 423). Threads that read the next slots meanwhile brought nothing more (logs 426, 429).
// BG3_READ_AHEAD=0: nothing that wasn't asked for.
static int ahead(void) {
    static int on = -1;
    if (on < 0) on = !getenv("BG3_READ_AHEAD") || atoi(getenv("BG3_READ_AHEAD"));
    return on;
}
enum { PARTS = SLOT / PART };
static int in_a_row(int id, int64_t at, size_t part, const Slot *s) { // whether the two parts before this one have been asked for
    int n = 0;
    while (n < 2 && part && s->wanted >> (part - 1) & 1) n++, part--;
    if (n < 2 && !part && (s = find(id, at - SLOT)))
        for (part = PARTS; n < 2 && s->wanted >> (part - 1) & 1; part--) n++;
    return n == 2;
}

// Reads what is missing of `fill` into a slot. Called and left with the lock, which it lets go of meanwhile.
static void fill_in(Slot *s, uint8_t fill, int64_t size, ArchiveRead from, void *file) {
    const int64_t at = s->at;
    s->filling = 1;
    s->users++;
    gm_unlock(&g_lock);
    uint8_t got = 0;
    uint64_t reads = 0, bytes = 0;
    for (int p = 0; p < SLOT / PART;) {
        int q = p;
        while (q < SLOT / PART && fill >> q & 1) q++;
        if (q == p) { p++; continue; }
        int64_t start = at + (int64_t)p * PART, end = at + (int64_t)q * PART;
        if (end > size) end = size;
        ssize_t r = start < end ? from(file, s->mem + p * PART, (size_t)(end - start), start) : 0;
        if (r == (start < end ? end - start : 0))
            for (int k = p; k < q; k++) got |= (uint8_t)(1 << k);
        reads++, bytes += r > 0 ? (uint64_t)r : 0;
        p = q;
    }
    gm_lock(&g_lock);
    g_did.reads += reads, g_did.read_bytes += bytes;
    s->have |= got;
    s->filling = 0;
    s->users--;
    gc_broadcast(&g_filled);
}

// Everything within one slot.
static ssize_t read_slot(int id, int64_t size, ArchiveRead from, void *file, uint8_t *buf, size_t n, int64_t off) {
    int64_t at = off & ~(int64_t)(SLOT - 1);
    size_t in = (size_t)(off - at);
    uint8_t want = 0;
    for (size_t p = in / PART; p <= (in + n - 1) / PART; p++) want |= (uint8_t)(1 << p);
    const size_t first = in / PART;
    uint64_t waits = 0; // since when
    gm_lock(&g_lock);
    Slot *s;
    for (;;) {
        s = find(id, at);
        if (!s && !(s = take(id, at))) {
            gm_unlock(&g_lock);
            return from(file, buf, n, off);
        }
        if ((s->have & want) == want) break;
        if (!waits) waits = os_monotonic_ns();
        if (s->filling) {
            gc_wait(&g_filled, &g_lock, NULL);
            continue; // it may be another place's by now
        }
        uint8_t fill = g_blocks[id] ? ALL : ahead() && in_a_row(id, at, first, s) ? (uint8_t)(ALL << first) : want;
        fill &= (uint8_t)~s->have;
        fill_in(s, fill, size, from, file);
        if ((s->have & want) != want) { // the file will say what is wrong
            gm_unlock(&g_lock);
            return from(file, buf, n, off);
        }
        break;
    }
    if (waits) __atomic_fetch_add(&g_did.waited, os_monotonic_ns() - waits, __ATOMIC_RELAXED);
    s->used = ++g_now;
    s->wanted |= want;
    s->users++;
    gm_unlock(&g_lock);
    memcpy(buf, s->mem + in, n);
    gm_lock(&g_lock);
    s->users--;
    gm_unlock(&g_lock);
    return (ssize_t)n;
}

// BG3_READ_LOG=<file>: every read, as milliseconds since the first archive, archive, offset and size.
static void log_read(int id, int64_t off, size_t n) {
    static FILE *f;
    static int state; // 0: not asked yet, 1: off, 2: on
    if (__atomic_load_n(&state, __ATOMIC_ACQUIRE) == 1) return;
    gm_lock(&g_lock);
    if (!state) {
        const char *path = getenv("BG3_READ_LOG");
        f = path ? fopen(path, "w") : NULL;
        __atomic_store_n(&state, f ? 2 : 1, __ATOMIC_RELEASE);
    }
    if (f) {
        static int named;
        for (; named < g_paths; named++) fprintf(f, "archive %d %s\n", named, g_path[named]);
        fprintf(f, "%llu %d %lld %zu\n", (unsigned long long)(os_monotonic_ns() - g_start) / 1000000, id, (long long)off, n);
    }
    gm_unlock(&g_lock);
}

ssize_t archive_read(int id, int64_t size, ArchiveRead from, void *file, void *buf, size_t n, int64_t off) {
    if (off >= 0 && off < size && (int64_t)n > size - off) n = (size_t)(size - off);
    if (off < 0 || off >= size || !n) return from(file, buf, n, off);
    int direct = n > BIG && !g_blocks[id];
    log_read(id, off, n);
    __atomic_fetch_add(direct ? &g_did.passed : &g_did.asked, 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(direct ? &g_did.passed_bytes : &g_did.asked_bytes, n, __ATOMIC_RELAXED);
    if (direct) return timed(from, file, buf, n, off);
    size_t done = 0;
    while (done < n) {
        size_t part = SLOT - (size_t)((off + (int64_t)done) & (SLOT - 1));
        if (part > n - done) part = n - done;
        ssize_t r = read_slot(id, size, from, file, (uint8_t *)buf + done, part, off + (int64_t)done);
        if (r < 0) return done ? (ssize_t)done : r;
        done += (size_t)r;
        if ((size_t)r < part) break;
    }
    return (ssize_t)done;
}

static uint64_t g_reported;
uint64_t archive_bytes_read(void) {
    return __atomic_load_n(&g_reported, __ATOMIC_RELAXED) + __atomic_load_n(&g_did.read_bytes, __ATOMIC_RELAXED) +
           __atomic_load_n(&g_did.passed_bytes, __ATOMIC_RELAXED);
}
void archive_report(char *text, size_t size) {
    static uint64_t then;
    if (!then) then = g_start;
    uint64_t v[7], *from = &g_did.asked, now = os_monotonic_ns();
    for (int i = 0; i < 7; i++) v[i] = __atomic_exchange_n(from + i, 0, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_reported, v[3] + v[5], __ATOMIC_RELAXED);
    snprintf(text, size, "archives, last %.0f s: %llu reads of %llu MiB, for which %llu of %llu MiB from the card; and %llu large ones, %llu MiB; %.2f s of waiting for the card; cache %d MiB",
             (double)(now - then) / 1e9, (unsigned long long)v[0], (unsigned long long)v[1] >> 20, (unsigned long long)v[2],
             (unsigned long long)v[3] >> 20, (unsigned long long)v[4], (unsigned long long)v[5] >> 20, (double)v[6] / 1e9, g_count);
    then = now;
}
