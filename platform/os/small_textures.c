// The game's large textures without their finest level, in an archive of their own.
//
// At 480p the finest level of a texture from 1024 pixels on is hardly ever used, and to save memory vk_slim.c leaves it out. But the game reads
// it all the same: each file in Textures.pak is one LZ4 block, with the finest level first, so nothing can be skipped. When a conversation
// starts that is over a gigabyte (log 422), and until it has come clothes look flat. Here the same files are written again without that level: a
// quarter of the bytes for the same picture. The game takes a file from the archive with the highest priority, which is how its own patches
// work, so it needs nothing but this archive in its Data folder.
//
// The archive's format, version 18: "LSPK", version, place and size of the list, flags, priority, 16 bytes that may be zero, number of parts; the
// list is one LZ4 block of 272 bytes per file, after the number of files and its size.
// Flag 2 is what archives of textures have. With flag 16, which Textures.pak has too, the game wants a second table behind the list and refuses the archive
// without it (216 bytes per file, read at 0x1427089d8).
#include "small_textures.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { HEADER = 40, ENTRY = 272, NAME = 256, PARTS = 32, WORKERS = 6, LEAST = 1024, PRIORITY = 1, ALIGN = 64 };
enum { STORED = 0, LZ4 = 2, FAST = 0x10 }; // how a file is packed: the lower four bits; the upper ones say how hard it was tried
typedef struct { char name[NAME]; uint64_t at; uint32_t size, full; uint8_t part, how; } File;

static uint32_t get32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t get64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

// ---- LZ4 blocks
static int length(const uint8_t **in, const uint8_t *end, uint64_t *n) {
    uint8_t b;
    do {
        if (*in >= end) return 0;
        *n += b = *(*in)++;
    } while (b == 255);
    return 1;
}
int64_t small_lz4_unpack(const uint8_t *in, uint64_t n, uint8_t *out, uint64_t room) {
    const uint8_t *end = in + n;
    uint64_t at = 0;
    while (in < end) {
        const uint8_t token = *in++;
        uint64_t l = token >> 4, m = token & 15;
        if (l == 15 && !length(&in, end, &l)) return -1;
        if (l > (uint64_t)(end - in) || l > room - at) return -1;
        memcpy(out + at, in, l), at += l, in += l;
        if (in == end) return (int64_t)at; // the last piece has no copy
        if (end - in < 2) return -1;
        const uint64_t back = in[0] | (uint64_t)in[1] << 8;
        in += 2;
        if (m == 15 && !length(&in, end, &m)) return -1;
        m += 4;
        if (!back || back > at || m > room - at) return -1;
        if (back >= m) memcpy(out + at, out + at - back, m), at += m;
        else for (; m; m--, at++) out[at] = out[at - back];
    }
    return -1;
}
static uint8_t *lengthen(uint8_t *o, uint64_t n) {
    for (; n >= 255; n -= 255) *o++ = 255;
    *o++ = (uint8_t)n;
    return o;
}
static uint8_t *piece(uint8_t *o, const uint8_t *end, const uint8_t *from, uint64_t l, uint64_t back, uint64_t m) { // m 0: the last one
    if (l + l / 255 + m / 255 + 16 > (uint64_t)(end - o)) return NULL;
    uint8_t *token = o++;
    *token = (uint8_t)((l < 15 ? l : 15) << 4);
    if (l >= 15) o = lengthen(o, l - 15);
    memcpy(o, from, l), o += l;
    if (!m) return o;
    *o++ = (uint8_t)back, *o++ = (uint8_t)(back >> 8);
    *token |= (uint8_t)(m - 4 < 15 ? m - 4 : 15);
    return m - 4 >= 15 ? lengthen(o, m - 4 - 15) : o;
}
uint64_t small_lz4_pack(const uint8_t *in, uint64_t n, uint8_t *out, uint64_t room) {
    enum { BITS = 14 };
    uint32_t *last = calloc((size_t)1 << BITS, sizeof *last); // where these four bytes were seen, plus 1
    uint8_t *o = out;
    const uint8_t *end = out + room;
    uint64_t from = 0, misses = 0;
    if (!last || n > UINT32_MAX - 1) { free(last); return 0; }
    for (uint64_t i = 0; n > 12 && i + 12 < n && o;) { // the format wants the last 5 bytes plain, and no copy to start in the last 12
        const uint32_t w = get32(in + i), h = w * 2654435761u >> (32 - BITS);
        const uint64_t was = last[h];
        last[h] = (uint32_t)i + 1;
        if (!was || i - (was - 1) > 65535 || get32(in + was - 1) != w) {
            i += 1 + (misses++ >> 6); // quicker through what can't be packed
            continue;
        }
        uint64_t a = was - 1, b = i, m = 4;
        while (b + m + 8 <= n - 5 && get64(in + a + m) == get64(in + b + m)) m += 8;
        while (b + m < n - 5 && in[a + m] == in[b + m]) m++;
        while (a && b > from && in[a - 1] == in[b - 1]) a--, b--, m++;
        o = piece(o, end, in + from, b - from, b - a, m);
        from = i = b + m, misses = 0;
    }
    free(last);
    if (o) o = piece(o, end, in + from, n - from, 0, 0);
    return o ? (uint64_t)(o - out) : 0;
}

// ---- One texture (DDS): "DDS ", 124 bytes, 20 more for the newer formats, then the levels from the finest on
static uint32_t block_bytes(const uint8_t *file, uint64_t size, uint32_t *head) {
    const uint32_t cc = get32(file + 84);
#define CC(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
    *head = 128;
    if (cc == CC('D', 'X', 'T', '1') || cc == CC('B', 'C', '4', 'U')) return 8;
    if (cc == CC('D', 'X', 'T', '3') || cc == CC('D', 'X', 'T', '5') || cc == CC('B', 'C', '5', 'U') || cc == CC('A', 'T', 'I', '2')) return 16;
    if (cc != CC('D', 'X', '1', '0') || size < 148 || get32(file + 132) != 3 || get32(file + 136) || get32(file + 140) != 1) return 0; // flat, no cube, one of them
    *head = 148;
    const uint32_t f = get32(file + 128); // DXGI_FORMAT
    return (f >= 70 && f <= 72) || (f >= 79 && f <= 81) ? 8 : (f >= 73 && f <= 78) || (f >= 82 && f <= 84) || (f >= 94 && f <= 99) ? 16 : 0;
}
uint64_t small_texture_cut(uint8_t *file, uint64_t size) {
    uint32_t head;
    if (size < 128 || memcmp(file, "DDS ", 4) || get32(file + 4) != 124) return 0;
    const uint32_t h = get32(file + 12), w = get32(file + 16), levels = get32(file + 28), block = block_bytes(file, size, &head), side = w > h ? w : h;
    // The same ones as in vk_slim.c
    if (!block || side < LEAST || side > 16384 || !w || !h || (w | h) % 8 || get32(file + 112) || levels < 32u - (uint32_t)__builtin_clz(side) - 2 || levels > 15) return 0;
    const uint64_t first = (uint64_t)(w / 4) * (h / 4) * block;
    uint64_t all = head;
    for (uint32_t i = 0; i < levels; i++) {
        const uint64_t a = w >> i ? w >> i : 1, b = h >> i ? h >> i : 1;
        all += (a + 3) / 4 * ((b + 3) / 4) * block;
    }
    if (all != size) return 0; // not laid out as expected
    put32(file + 12, h / 2), put32(file + 16, w / 2), put32(file + 28, levels - 1);
    if (get32(file + 20) == first) put32(file + 20, (uint32_t)(first / 4)); // the size of the first level
    else if (get32(file + 20) == w / 4 * block) put32(file + 20, w / 8 * block);
    memmove(file + head, file + head + first, size - head - first);
    return size - first;
}

// ---- The archive
typedef struct { uint8_t *p; uint64_t size; } Room;
static int at_least(Room *r, uint64_t n) {
    if (r->size >= n) return 1;
    free(r->p);
    r->p = malloc(n), r->size = r->p ? n : 0;
    return r->p != NULL;
}
typedef struct {
    const char *data;
    const int *stop;
    SmallTextures *now;
    pthread_mutex_t lock;
    File *file;
    uint8_t *list; // of the new archive
    uint32_t files, next, made;
    uint64_t end;
    FILE *out;
    int failed;
} Work;

static int part_name(char *to, size_t room, const char *data, int part) {
    return part ? snprintf(to, room, "%s/Textures_%d.pak", data, part) : snprintf(to, room, "%s/Textures.pak", data);
}
static int read_at(FILE *f, uint64_t at, void *to, uint64_t n) { return f && !fseeko(f, (off_t)at, SEEK_SET) && fread(to, 1, n, f) == n; }
static int by_place(const void *a, const void *b) {
    const File *x = a, *y = b;
    return x->part != y->part ? (x->part > y->part) - (x->part < y->part) : (x->at > y->at) - (x->at < y->at);
}
static int put_out(Work *w, const File *f, const uint8_t *bytes, uint64_t size, uint64_t full, int how) { // with the lock
    static const uint8_t none[ALIGN];
    const uint64_t gap = (ALIGN - w->end % ALIGN) % ALIGN;
    if (fwrite(none, 1, gap, w->out) != gap || fwrite(bytes, 1, size, w->out) != size) return 0;
    w->end += gap;
    uint8_t *e = w->list + (uint64_t)w->made++ * ENTRY;
    memset(e, 0, ENTRY), memcpy(e, f->name, NAME);
    put32(e + NAME, (uint32_t)w->end), e[NAME + 4] = (uint8_t)(w->end >> 32), e[NAME + 5] = (uint8_t)(w->end >> 40), e[NAME + 7] = (uint8_t)how;
    put32(e + NAME + 8, (uint32_t)size), put32(e + NAME + 12, how == STORED ? 0 : (uint32_t)full);
    w->end += size;
    return 1;
}
static int one(Work *w, const File *f, FILE **part, Room *in, Room *plain, Room *packed) {
    if (!part[f->part]) {
        char name[600];
        part_name(name, sizeof name, w->data, f->part);
        if (!(part[f->part] = fopen(name, "rb"))) return 0;
        setvbuf(part[f->part], NULL, _IONBF, 0);
    }
    if (!at_least(in, f->size) || !at_least(plain, f->full) || !read_at(part[f->part], f->at, in->p, f->size)) return 0;
    if (small_lz4_unpack(in->p, f->size, plain->p, f->full) != (int64_t)f->full) return 0;
    const uint64_t n = small_texture_cut(plain->p, f->full);
    uint64_t p = 0;
    if (n && !at_least(packed, n)) return 0;
    if (n) p = small_lz4_pack(plain->p, n, packed->p, n - n / 16); // what hardly gets smaller stays plain
    pthread_mutex_lock(&w->lock);
    const int ok = !n || put_out(w, f, p ? packed->p : plain->p, p ? p : n, n, p ? LZ4 | FAST : STORED);
    w->now->read += f->size, w->now->done++, w->now->written = w->end;
    if (n) w->now->before += f->size;
    pthread_mutex_unlock(&w->lock);
    return ok;
}
static void *worker(void *arg) {
    Work *w = arg;
#ifdef __SWITCH__
    void switch2_spread(void);
    switch2_spread(); // else a new thread stays on one core
#endif
    FILE *part[PARTS] = {0};
    Room in = {0}, plain = {0}, packed = {0};
    for (;;) {
        pthread_mutex_lock(&w->lock);
        const int go = !w->failed && !(w->stop && __atomic_load_n(w->stop, __ATOMIC_RELAXED)) && w->next < w->files;
        const File *f = go ? &w->file[w->next++] : NULL;
        pthread_mutex_unlock(&w->lock);
        if (!f) break;
        if (one(w, f, part, &in, &plain, &packed)) continue;
        pthread_mutex_lock(&w->lock);
        if (!w->failed++) fprintf(stderr, "[textures] stopped at %s\n", f->name);
        pthread_mutex_unlock(&w->lock);
    }
    for (int i = 0; i < PARTS; i++) if (part[i]) fclose(part[i]);
    free(in.p), free(plain.p), free(packed.p);
    return NULL;
}
static int read_list(Work *w) { // of Textures.pak: what may be large enough
    char name[600];
    uint8_t head[HEADER], two[8];
    part_name(name, sizeof name, w->data, 0);
    FILE *f = fopen(name, "rb");
    int ok = 0;
    uint8_t *packed = NULL, *list = NULL;
    if (read_at(f, 0, head, sizeof head) && !memcmp(head, "LSPK", 4) && get32(head + 4) == 18 && read_at(f, get64(head + 8), two, sizeof two)) {
        const uint32_t n = get32(two), size = get32(two + 4);
        const uint64_t full = (uint64_t)n * ENTRY;
        if (n && n < 1000000 && size < 256u << 20 && (packed = malloc(size)) && (list = malloc(full)) && (w->file = malloc((uint64_t)n * sizeof *w->file)) && read_at(f, get64(head + 8) + 8, packed, size))
            ok = small_lz4_unpack(packed, size, list, full) == (int64_t)full;
        for (uint32_t i = 0; ok && i < n; i++) {
            const uint8_t *e = list + (uint64_t)i * ENTRY;
            File *t = &w->file[w->files];
            memcpy(t->name, e, NAME), t->name[NAME - 1] = 0;
            t->at = get32(e + NAME) | (uint64_t)e[NAME + 4] << 32 | (uint64_t)e[NAME + 5] << 40, t->part = e[NAME + 6], t->how = e[NAME + 7];
            t->size = get32(e + NAME + 8), t->full = get32(e + NAME + 12);
            const size_t l = strlen(t->name);
            // 1024 by 512 with half a byte per pixel is the least that can be cut
            if (l > 4 && (!strcmp(t->name + l - 4, ".dds") || !strcmp(t->name + l - 4, ".DDS")) && (t->how & 15) == LZ4 && t->part < PARTS && t->full >= 64u << 10) w->files++;
        }
        if (ok) qsort(w->file, w->files, sizeof *w->file, by_place);
    }
    if (f) fclose(f);
    free(packed), free(list);
    return ok && w->files;
}
static int finish(Work *w) { // the list and the header
    const uint64_t full = (uint64_t)w->made * ENTRY, room = full + full / 255 + 64;
    uint8_t *packed = malloc(room), head[HEADER] = {0}, two[8];
    const uint64_t n = packed ? small_lz4_pack(w->list, full, packed, room) : 0;
    memcpy(head, "LSPK", 4), put32(head + 4, 18), memcpy(head + 8, &w->end, 8), put32(head + 16, (uint32_t)n + 8), head[20] = 2, head[21] = PRIORITY, head[38] = 1;
    put32(two, w->made), put32(two + 4, (uint32_t)n);
    const int ok = n && fwrite(two, 1, 8, w->out) == 8 && fwrite(packed, 1, n, w->out) == n && !fseeko(w->out, 0, SEEK_SET) && fwrite(head, 1, HEADER, w->out) == HEADER;
    free(packed);
    return ok;
}
int small_textures_make(const char *data, const char *out, int threads, SmallTextures *now, const int *stop) {
    char part[600];
    SmallTextures own;
    Work w = {.data = data, .stop = stop, .now = now ? now : &own, .end = HEADER, .lock = PTHREAD_MUTEX_INITIALIZER};
    memset(w.now, 0, sizeof *w.now);
    snprintf(part, sizeof part, "%s.part", out); // not ".pak", which the game would read
    int ok = read_list(&w) && (w.list = malloc((uint64_t)w.files * ENTRY)) && (w.out = fopen(part, "wb"));
    if (ok) {
        const uint8_t none[HEADER] = {0};
        pthread_t t[WORKERS];
        int n = 0;
        w.now->files = w.files;
        ok = fwrite(none, 1, HEADER, w.out) == HEADER;
        if (threads > WORKERS) threads = WORKERS;
        while (ok && n < threads - 1 && !pthread_create(&t[n], NULL, worker, &w)) n++;
        if (ok) worker(&w);
        while (n) pthread_join(t[--n], NULL);
        ok = ok && !w.failed && w.next == w.files && w.now->done == w.files && w.made && finish(&w);
    }
    if (w.out && fclose(w.out)) ok = 0;
    if (ok) remove(out), ok = !rename(part, out);
    if (!ok && w.out) remove(part);
    free(w.file), free(w.list);
    if (ok) fprintf(stderr, "[textures] %u of %u large ones without their finest level: %llu MiB instead of %llu\n", w.made, w.files, (unsigned long long)(w.end >> 20), (unsigned long long)(w.now->before >> 20));
    return ok;
}
