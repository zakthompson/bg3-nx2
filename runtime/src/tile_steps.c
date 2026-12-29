// BG3_TILE_STEPS=1: where the pieces of streamed textures wait on their way to the graphics chip. Every frame the game goes through
// the pieces that were asked for (`TAKE`), puts those that are read and unpacked into a queue, and gives the queue to the graphics
// chip (`FLUSH`). One line for each time, with how many are waiting, how many of them are ready, what may go through at once, and
// who called. 2: also which pieces came, for tools outside: "ms since the last line's start, set, number of the piece, how
// many ms before that it was asked for first, how often there was no place for it", written when
// nothing has come for two seconds or six are over. The five ways of asking for pieces (`ask`) get a line for each call as well.
// BG3_TILE_REFUSE=<sum>: the ways of asking that do nothing: 1, 2, 4 and so on for the entries of `ask`.
// Only for finding out.
#include "tile_steps.h"
#include "keep.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, MOST = 100000 };
static const uint64_t TAKE = 0x142ebe950 /* (rdi: the list) */, FLUSH = 0x142ebd270 /* (rdi: the queue) */;
static const uint32_t take_is[4] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */, 0xa9bf388d /* stp x13, x14, … */, 0xa9bf3083 /* stp x3, x12, … */},
                      flush_is[4] = {0xa9bf7bfd, 0xb94020e2 /* ldr w2, [x7, #32] */, 0x6a02005f /* tst w2, w2 */, 0x540000a1 /* b.ne +0x20 */};
// All begin alike. What each is for is a guess from its code: whole levels of a texture; a rectangle of one; the next two aren't clear;
// what the last frames needed, by its picture.
static const struct { uint64_t va; const char *name; } ask[] = {{0x142196560, "levels"}, {0x142196680, "rectangle"}, {0x14669c040, "669c040"}, {0x14669c690, "669c690"}, {0x142195cc0, "seen"}};
enum { ASKS = sizeof ask / sizeof *ask };
__attribute__((used)) uint64_t bg3_tiles_ask_on[ASKS];
static uint32_t g_refuse;
static const uint64_t WANT = 0x142196830 /* (rdi: list, rsi: number of the piece and of the set) */;
extern char bg3_tiles_want_hook[];
__attribute__((used)) uint64_t bg3_tiles_want_on;
__attribute__((used)) uint64_t bg3_tiles_take_on, bg3_tiles_flush_on, bg3_tiles_flush_full;
extern char bg3_tiles_take_hook[], bg3_tiles_flush_hook[];

__asm__(".text\n.p2align 4\n.globl " SYM("bg3_tiles_take_hook") "\n" SYM("bg3_tiles_take_hook") ":\n"
        KEEP "mov x0, x7\n mov x1, x4\n bl " SYM("bg3_tiles_take") "\n" BRING_BACK
        "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n" LOAD("x16", "bg3_tiles_take_on") "br x16\n"
        ".p2align 4\n.globl " SYM("bg3_tiles_flush_hook") "\n" SYM("bg3_tiles_flush_hook") ":\n"
        KEEP "mov x0, x7\n mov x1, x4\n bl " SYM("bg3_tiles_flush") "\n" BRING_BACK
        "stp x29, x30, [sp, #-16]!\n ldr w2, [x7, #32]\n tst w2, w2\n b.ne 1f\n" LOAD("x16", "bg3_tiles_flush_on") "br x16\n"
        "1: " LOAD("x16", "bg3_tiles_flush_full") "br x16\n");

extern char bg3_tiles_ask0[], bg3_tiles_ask1[], bg3_tiles_ask2[], bg3_tiles_ask3[], bg3_tiles_ask4[];
#ifdef __APPLE__
#define ASK_ON(k) "adrp x16, _bg3_tiles_ask_on@PAGE\n add x16, x16, _bg3_tiles_ask_on@PAGEOFF\n ldr x16, [x16, #8*" k "]\n"
#else
#define ASK_ON(k) "adrp x16, bg3_tiles_ask_on\n add x16, x16, :lo12:bg3_tiles_ask_on\n ldr x16, [x16, #8*" k "]\n"
#endif
#define ASK(k)                                                                                                                      \
    __asm__(".text\n.p2align 4\n.globl " SYM("bg3_tiles_ask" k) "\n" SYM("bg3_tiles_ask" k) ":\n"                                  \
            KEEP "mov x3, x2\n mov x2, x6\n mov x1, x7\n mov w0, #" k "\n bl " SYM("bg3_tiles_ask") "\n mov w17, w0\n" BRING_BACK "cbnz w17, 1f\n" \
            "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n" ASK_ON(k) "br x16\n" \
            "1: mov x0, #0\n ldr x16, [x4], #8\n mov w17, #0\n ret\n") // as if there had been nothing to ask for
ASK("0"); ASK("1"); ASK("2"); ASK("3"); ASK("4");

static uint64_t at64(uint64_t p) { uint64_t v; memcpy(&v, (const void *)(uintptr_t)p, 8); return v; }
static uint32_t at32(uint64_t p) { uint32_t v; memcpy(&v, (const void *)(uintptr_t)p, 4); return v; }
enum { KEEPS = 65536 };
static struct { uint32_t at, set, piece, asked, refused; } g_came[KEEPS]; // only the thread that goes through the pieces is here
// Pieces asked for that haven't come yet, by their number; one that finds its place taken by another isn't followed.
enum { WANTS = 1 << 18 };
static struct { uint64_t key, first; uint32_t refused; } g_want[WANTS];
static int g_want_lock;
static void want_lock(void) { while (__atomic_exchange_n(&g_want_lock, 1, __ATOMIC_ACQUIRE)) {} }
static void want_unlock(void) { __atomic_store_n(&g_want_lock, 0, __ATOMIC_RELEASE); }
static uint32_t want_place(uint64_t key) { return (uint32_t)((key * 0x9e3779b97f4a7c15ull) >> 46); }
static uint32_t g_n;
static uint64_t g_first, g_last;
static int g_which;
static double ms(void) { return (double)os_monotonic_ns() / 1e6; }

__attribute__((used)) void bg3_tiles_take(uint64_t list, uint64_t stack) {
    uint32_t n = 0, ready = 0, dropped = 0;
    for (uint64_t p = at64(list + 0x28); p && n < MOST; p = at64(p + 8)) n++, ready += *(const uint8_t *)(uintptr_t)(p + 0x48) != 0, dropped += *(const uint8_t *)(uintptr_t)(p + 0x74) != 0;
    const uint64_t now = os_monotonic_ns();
    if (g_which && ready) {
        if (!g_n) g_first = now;
        g_last = now;
        for (uint64_t p = at64(list + 0x28); p && g_n < KEEPS; p = at64(p + 8))
            if (*(const uint8_t *)(uintptr_t)(p + 0x48)) {
                const uint64_t key = at64(p + 0x18);
                g_came[g_n].at = (uint32_t)((now - g_first) / 1000000), g_came[g_n].set = (uint32_t)(key >> 32), g_came[g_n].piece = (uint32_t)key, g_came[g_n].asked = g_came[g_n].refused = 0;
                const uint32_t w = want_place(key);
                want_lock();
                if (g_want[w].first && g_want[w].key == key) g_came[g_n].asked = (uint32_t)((now - g_want[w].first) / 1000000), g_came[g_n].refused = g_want[w].refused, g_want[w].first = 0;
                want_unlock();
                g_n++;
            }
    }
    if (g_n && (now - g_last > 2000000000ull || now - g_first > 6000000000ull)) {
        char line[1600]; // written at once, as other threads log as well
        for (uint32_t i = 0, at = 0; i < g_n; i++) {
            if (!at) at = (uint32_t)snprintf(line, sizeof line, "[came] %.1f", (double)g_first / 1e6);
            at += (uint32_t)snprintf(line + at, sizeof line - at, " %u,%u,%x,%u,%u", g_came[i].at, g_came[i].set, g_came[i].piece, g_came[i].asked, g_came[i].refused);
            if (at > sizeof line - 80 || i + 1 == g_n) fprintf(stderr, "%s\n", line), at = 0;
        }
        g_n = 0;
    }
    // The library's own answer to a cache that is too full: when more pieces are used in a frame than `limit` of all, everything is asked for
    // 0.1 of a level coarser, frame by frame; below two thirds of that it goes back by 0.05. A limit of 0 or less turns it off, and the game says -1.
    const uint64_t caches = at64(at64(list) + 0x70);
    static float was = 0;
    for (uint32_t i = 0; caches && i < at32(at64(list) + 0x78) && i < 4; i++) {
        const uint64_t c = at64(caches + 8 * i);
        if (!c) continue;
        float limit, coarser;
        memcpy(&limit, (const void *)(uintptr_t)(c + 0x110), 4), memcpy(&coarser, (const void *)(uintptr_t)(c + 0x114), 4);
        if (coarser != was || n >= 64) fprintf(stderr, "[cache] %.1f %u: %u of %u used, limit %.2f, coarser by %.2f\n", ms(), i, at32(c + 0x118), at32(c + 0x100), limit, coarser);
        was = coarser;
    }
    if (n) fprintf(stderr, "[steps] %.1f take: %u asked for, %u ready, %u given up; budget %u; from %llx\n", ms(), n, ready, dropped, at32(at64(list) + 0x16f8), (unsigned long long)at64(stack));
}
__attribute__((used)) void bg3_tiles_flush(uint64_t queue, uint64_t stack) {
    static int said; // what takes the pieces: the function that says how many fit (the library offers 128 and takes no more)
    if (!said++) {
        const uint64_t side = at64(at64(queue + 8) + 8), up = at64(side + 0x48), t = at64(up);
        fprintf(stderr, "[steps] the game's side: %llx, what uploads for it: %llx with", (unsigned long long)at64(side), (unsigned long long)t);
        for (uint32_t i = 0; i < 8; i++) fprintf(stderr, " %llx", (unsigned long long)at64(t + 8 * i));
        fprintf(stderr, "\n");
    }
    const uint32_t n = at32(queue + 0x20);
    if (n) fprintf(stderr, "[steps] %.1f flush: %u of at most %u, %u of at most %u rectangles; from %llx\n", ms(), n, at32(queue + 0x10), at32(queue + 0x40), at32(queue + 0x30), (unsigned long long)at64(stack));
}
__attribute__((used)) void bg3_tiles_want(uint64_t list, uint64_t piece) {
    const uint64_t key = at64(piece), now = os_monotonic_ns();
    const uint32_t w = want_place(key), full = !at32(list + 0x20);
    want_lock();
    if (!g_want[w].first || now - g_want[w].first > 20000000000ull) g_want[w].key = key, g_want[w].first = now, g_want[w].refused = 0; // after 20 s it is another story
    if (g_want[w].key == key) g_want[w].refused += full;
    want_unlock();
}
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_tiles_want_hook") "\n" SYM("bg3_tiles_want_hook") ":\n"
        KEEP "mov x0, x7\n mov x1, x6\n bl " SYM("bg3_tiles_want") "\n" BRING_BACK
        "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n" LOAD("x16", "bg3_tiles_want_on") "br x16\n");
__attribute__((used)) int bg3_tiles_ask(int which, uint64_t self, uint64_t second, uint64_t third, uint64_t stack) {
    const int no = g_refuse >> which & 1;
    fprintf(stderr, "[asked] %.1f %s%s: %llx, %llx, %llx; from %llx\n", ms(), ask[which].name, no ? " (refused)" : "", (unsigned long long)self, (unsigned long long)second, (unsigned long long)(uint32_t)third, (unsigned long long)at64(stack));
    return no;
}
static const Fn *find(const uint8_t *meta, uint32_t fns, uint64_t va) {
    const Fn *f = (const Fn *)(meta + HEADER);
    for (uint32_t i = 0; i < fns; i++) if (f[i].va == va) return &f[i];
    return NULL;
}
static void put(uint8_t *at, const char *hook) {
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t to = (uint64_t)(uintptr_t)hook;
    memcpy(at, jump, 8), memcpy(at + 8, &to, 8);
}
int bg3_tile_steps_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_TILE_STEPS");
    if (!e || atoi(e) <= 0) return 0;
    const Fn *t = find(meta, fns, TAKE), *f = find(meta, fns, FLUSH);
    if (!t || !f || (uint64_t)t->off + 16 > code_size || (uint64_t)f->off + 32 > code_size || memcmp(code + t->off, take_is, 16) || memcmp(code + f->off, flush_is, 16)) {
        fprintf(stderr, "[steps] the way of the streamed textures isn't what was expected; nothing is logged\n");
        return 0;
    }
    bg3_tiles_take_on = runs_at + t->off + 16, bg3_tiles_flush_on = runs_at + f->off + 16, bg3_tiles_flush_full = runs_at + f->off + 0x20;
    put(code + t->off, bg3_tiles_take_hook), put(code + f->off, bg3_tiles_flush_hook);
    char *const hook[ASKS] = {bg3_tiles_ask0, bg3_tiles_ask1, bg3_tiles_ask2, bg3_tiles_ask3, bg3_tiles_ask4};
    if (getenv("BG3_TILE_REFUSE")) g_refuse = (uint32_t)atoi(getenv("BG3_TILE_REFUSE"));
    for (int i = 0; i < ASKS; i++) {
        const Fn *a = find(meta, fns, ask[i].va);
        if (!a || (uint64_t)a->off + 16 > code_size || memcmp(code + a->off, take_is, 16)) { fprintf(stderr, "[steps] %s isn't what was expected\n", ask[i].name); continue; }
        bg3_tiles_ask_on[i] = runs_at + a->off + 16, put(code + a->off, hook[i]);
    }
    g_which = atoi(e) > 1;
    const Fn *w = find(meta, fns, WANT);
    if (g_which && w && (uint64_t)w->off + 16 <= code_size && !memcmp(code + w->off, take_is, 16)) bg3_tiles_want_on = runs_at + w->off + 16, put(code + w->off, bg3_tiles_want_hook);
    else if (g_which) fprintf(stderr, "[steps] the request for a piece isn't what was expected\n");
    fprintf(stderr, "[steps] logging the streamed textures\n");
    return 1;
}
