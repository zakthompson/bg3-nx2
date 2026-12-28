// A file of records, each a head and its data, only ever added to. At the start the heads are read into a table. A record that was
// cut short, or that is damaged, ends the file there: what follows is written over it. Half of the table is used at most, 32,768 records: with
// 8,192 the file was full after a few places, and the last battle worked out 2,100 of its 3,000 models anew each time (log 294).
#include "order_cache.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { MAGIC = 0x3152444f, VERSION = 1, SLOTS = 1 << 16, MOST_BYTES = 512 << 20 }; // "ODR1"
typedef struct { uint32_t magic, version; uint64_t a, b; uint32_t size, before, after, check; } Head;
typedef struct { uint64_t a, b; uint32_t at, size, before, after, check; } Entry; // `at`: of the data; 0: empty
static Entry *g_slot;
static int g_file = -1, g_tried, g_count, g_unwritten;
static uint32_t g_end;
unsigned bg3_order_cache_asked, bg3_order_cache_known; // for the log

static uint32_t sum(const void *data, uint32_t size) {
    const uint8_t *p = data;
    uint64_t s = 14695981039346656037ull;
    for (; size >= 8; p += 8, size -= 8) {
        uint64_t w;
        memcpy(&w, p, 8);
        s = (s ^ w) * 1099511628211ull, s ^= s >> 29;
    }
    for (; size; size--) s = (s ^ *p++) * 1099511628211ull;
    return (uint32_t)(s ^ s >> 32);
}
static uint32_t head_sum(const Head *h) { return sum(h, sizeof *h - 4); } // mixed with the data's
static int all_of(int in, void *data, uint32_t size) { // 0: all of it was read, or written
    for (uint8_t *p = data; size;) {
        const ssize_t n = in ? read(g_file, p, size) : write(g_file, p, size);
        if (n <= 0) return -1;
        p += n, size -= (uint32_t)n;
    }
    return 0;
}
static Entry *slot(OrderKey k) { // its own or an empty one
    uint32_t i = (uint32_t)((k.a ^ k.b * 0x9e3779b97f4a7c15ull) >> 40) % SLOTS;
    while (g_slot[i].at && (g_slot[i].a != k.a || g_slot[i].b != k.b)) i = (i + 1) % SLOTS;
    return &g_slot[i];
}
static void add(const Head *h, uint32_t at) {
    Entry *e = slot((OrderKey){h->a, h->b});
    g_count += !e->at;
    *e = (Entry){h->a, h->b, at, h->size, h->before, h->after, h->check};
}
static int ready(void) {
    if (g_tried++) return g_file >= 0;
    const char *name = getenv("BG3_ORDER_CACHE");
    if (!name || !*name || !(g_slot = calloc(SLOTS, sizeof *g_slot))) return 0;
    if ((g_file = open(name, O_RDWR | O_CREAT, 0666)) < 0) return 0;
    const off_t length = lseek(g_file, 0, SEEK_END);
    Head h;
    while (g_count < SLOTS / 2 && (off_t)g_end + (off_t)sizeof h <= length && lseek(g_file, g_end, SEEK_SET) == (off_t)g_end && !all_of(1, &h, sizeof h)) {
        if (h.magic != MAGIC || h.version != VERSION || h.size > MOST_BYTES || (off_t)g_end + (off_t)sizeof h + h.size > length) break;
        add(&h, g_end + (uint32_t)sizeof h);
        g_end += (uint32_t)sizeof h + h.size;
    }
    fprintf(stderr, "[index] %d models are known from earlier, %u of %lld KiB\n", g_count, g_end >> 10, (long long)length >> 10);
    return 1;
}
int bg3_order_cache_get(OrderKey key, void *out, uint32_t room, uint32_t *size, uint32_t *before, uint32_t *after) {
    if (!ready()) return ORDER_CACHE_NONE;
    bg3_order_cache_asked++;
    Entry *e = slot(key);
    if (!e->at || e->size > room) return ORDER_CACHE_NONE;
    Head h = {MAGIC, VERSION, e->a, e->b, e->size, e->before, e->after, 0};
    if (e->size && (lseek(g_file, e->at, SEEK_SET) != (off_t)e->at || all_of(1, out, e->size))) return ORDER_CACHE_NONE;
    if ((sum(out, e->size) ^ head_sum(&h)) != e->check) return ORDER_CACHE_NONE; // it is worked out again, and that is used from then on
    bg3_order_cache_known++;
    *size = e->size, *before = e->before, *after = e->after;
    return e->size ? ORDER_CACHE_FOUND : ORDER_CACHE_NOT_WORTH_IT;
}
void bg3_order_cache_put(OrderKey key, const void *data, uint32_t size, uint32_t before, uint32_t after) {
    if (!ready() || g_count >= SLOTS / 2 || size > MOST_BYTES - g_end - sizeof(Head)) return;
    Head h = {MAGIC, VERSION, key.a, key.b, size, before, after, 0};
    h.check = sum(data, size) ^ head_sum(&h);
    if (lseek(g_file, g_end, SEEK_SET) != (off_t)g_end || all_of(0, &h, sizeof h) || (size && all_of(0, (void *)(uintptr_t)data, size))) {
        fprintf(stderr, "[index] the file of known models can't be written; no more is added\n");
        g_end = MOST_BYTES - sizeof(Head);
        return;
    }
    add(&h, g_end + (uint32_t)sizeof h);
    g_end += (uint32_t)sizeof h + size, g_unwritten = 1;
}
void bg3_order_cache_flush(void) {
    if (g_unwritten) fsync(g_file), g_unwritten = 0;
}
