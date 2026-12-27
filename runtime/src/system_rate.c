// Every frame GameThread goes through more than 400 systems, nearly all one after the other, and the drawing waits for it. Some of
// them work out things that nobody misses for a frame or two.
//
//   BG3_SLOW_SYSTEMS=<n>  runs the systems below only every n-th frame (2 to 10), each in another one. With BG3_AB=systems:<seconds>
//                         in turns with the game's own way.
//
// None of them needs to know how much time has passed since its last run, and what they work out stays as it was meanwhile. But the
// game also tells a system what has been added and what has been removed, and it does so in one frame only: a sound that starts, a
// request, the game going on after a pause. A system that asks for such things runs whenever there are any. Which ones it asks for is
// known from its code, as the game's program has names for the numbers of the queries.
//
//   BG3_LATE_SYSTEMS=<ms> leaves out the systems of the second group below, but only in a frame that is late already: when more than so
//                         many ms (20 to 100) have passed since the system was last asked for. Never twice in a row, and not when there is
//                         news. With BG3_AB=late:<seconds> in turns with only counting how often it could have been left out.
//                         BG3_LATE_COUNT=1 only counts all the time.
//
//   BG3_NO_RECORDS=1      ecl::GameAnalyticsSystem does nothing. When somebody goes down in a battle, it puts together a record for the
//                         maker's statistics (who, by whom) and hands it over, on GameThread: 5 to 28 ms in 20 frames of one battle
//                         (log 260). Nothing else is done there.
//
// Not here: 142e42b70, what is picked (0.3 ms). It keeps what it knows about things that can be picked and forgets it when one of them
// dies or its tags or states change; without that news a dead character would go on as a living one.
//
// The hook sits at the beginning of a system's function, which then returns at once. The game runs whatever comes after the system
// as always.
#include "system_rate.h"
#include "../../platform/os/os.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
#define RECORDS 0x143711e20
enum { HEADER = 64, SELDOM = 3, SYSTEMS = 6, HOOK = 128, NEWS = 6, ADDED = 0x280, REMOVED = 0x290, ALL = 0x1ec }; // where a kind of entities has its lists of what is new, or the number of all
typedef struct { uint64_t query; uint32_t list; } News;
static const struct { uint64_t fn; News news[NEWS]; uint32_t is[4]; const char *what; } place[SYSTEMS] = {
    {0x142920ae0, {{0, 0}}, {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xf81f8c85 /* str x5, [x4, #-8]! */, 0xaa0403e5 /* mov x5, x4 */, 0xa9bf3c8e /* stp x14, x15, [x4, #-16]! */},
     "what stands between the camera and the characters"},
    {0x14292b930, {{0x147d57170, ADDED} /* another quality of this */, {0x147d571a0, ADDED} /* other settings */, {0x147d57230, ADDED} /* sounds that start */, {0x147d57210, REMOVED} /* that end */,
                   {0x147d57270, ADDED} /* the filters of both */, {0x147d57250, REMOVED}},
     {0xa9bf7bfd, 0xd100a084 /* sub x4, x4, #0x28 */, 0xf94108c2 /* ldr x2, [x6, #0x210] */, 0xaa0403e0 /* mov x0, x4 */},
     "which sounds are muffled"},
    {0x14263d5c0, {{0x147c0cfa8, ALL} /* characters that it doesn't know yet */, {0x147c0cfc8, ALL} /* what is left of those that are gone */},
     {0xa9bf7bfd, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */, 0xa9bf388d /* stp x13, x14, [x4, #-16]! */, 0xa9bf3083 /* stp x3, x12, [x4, #-16]! */}, "where characters that stand still may stand"},
    // from here on: only in late frames
    {0x1432a22a0, {{0x147d5ec98, ADDED} /* another distance for one of them */}, {0xa9bf7bfd, 0xd100a084, 0xf94108c2, 0xaa0403e0}, "which detail of the models to load"},
    {0x1433f2680, {{0x147c09678, ADDED}, {0x147c096c8, ADDED}, {0x147c096e8, REMOVED}, {0x147c09708, REMOVED}, {0x147c09748, REMOVED}, {0x147c09788, REMOVED}},
     {0xa9bf7bfd, 0xd100a084, 0xf94108c8 /* ldr x8, [x6, #0x210] */, 0xaa0403e0}, "the crowds"},
    {0x1426d91c0, {{0x147bf86c8, ADDED} /* models that were loaded again */, {0x147c01ee0, ADDED} /* what is near has changed */}, {0xa9bf7bfd, 0xd100a084, 0xf94108c8, 0xaa0403e0},
     "surfaces on the ground"},
};
uint64_t bg3_system_rate_on[SYSTEMS]; // where each goes on
static uint64_t g_late, g_last[SYSTEMS]; // ns; when each was last asked for
static uint32_t g_counts_only, g_lates[SYSTEMS], g_missed[SYSTEMS]; // how often late; whether it was left out the last time
static uint32_t g_every, g_runs_all, g_calls[SYSTEMS], g_left[SYSTEMS], g_asked[SYSTEMS];
static News g_news[SYSTEMS][NEWS]; // with the places where the numbers of the queries are, 0: none
extern char bg3_system_rate_hooks[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define AT(r, s) "adrp " r ", _" s "@PAGE\n add " r ", " r ", _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define AT(r, s) "adrp " r ", " s "\n add " r ", " r ", :lo12:" s "\n"
#endif
// At the beginning of a function the game has its arguments in x7, x6, x2, x1, x8, x9 (none in the vector registers here), its stack
// in x4 and what has to be kept in x3, x5, x12 to x15. x16, x17, x22 and x23 are free. The return address is on the game's stack.
#define BEGIN(k) ".p2align 7\n stp x29, x30, [sp, #-160]!\n mov w17, #" k "\n bl 9f\n ldp x29, x30, [sp], #160\n cbnz w16, 1f\n" \
                 "ldr x16, [x4], #8\n mov w17, #0\n ret\n1:" AT("x16", "bg3_system_rate_on") "ldr x16, [x16, #8*" k "]\n"
__asm__(".text\n.p2align 7\n.globl " SYM("bg3_system_rate_hooks") "\n" SYM("bg3_system_rate_hooks") ":\n"
        BEGIN("0") "stp x29, x30, [sp, #-16]!\n str x5, [x4, #-8]!\n mov x5, x4\n stp x14, x15, [x4, #-16]!\n br x16\n"
        BEGIN("1") "stp x29, x30, [sp, #-16]!\n sub x4, x4, #0x28\n ldr x2, [x6, #0x210]\n mov x0, x4\n br x16\n"
        BEGIN("2") "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n br x16\n"
        BEGIN("3") "stp x29, x30, [sp, #-16]!\n sub x4, x4, #0x28\n ldr x2, [x6, #0x210]\n mov x0, x4\n br x16\n"
        BEGIN("4") "stp x29, x30, [sp, #-16]!\n sub x4, x4, #0x28\n ldr x8, [x6, #0x210]\n mov x0, x4\n br x16\n"
        BEGIN("5") "stp x29, x30, [sp, #-16]!\n sub x4, x4, #0x28\n ldr x8, [x6, #0x210]\n mov x0, x4\n br x16\n"
        ".p2align 7\n9: str x30, [sp, #16]\n stp x0, x1, [sp, #24]\n stp x2, x3, [sp, #40]\n stp x4, x5, [sp, #56]\n stp x6, x7, [sp, #72]\n"
        "stp x8, x9, [sp, #88]\n stp x10, x11, [sp, #104]\n stp x12, x13, [sp, #120]\n stp x14, x15, [sp, #136]\n mov w0, w17\n mov x1, x6\n bl " SYM("bg3_system_runs") "\n mov w16, w0\n"
        "ldp x0, x1, [sp, #24]\n ldp x2, x3, [sp, #40]\n ldp x4, x5, [sp, #56]\n ldp x6, x7, [sp, #72]\n ldp x8, x9, [sp, #88]\n ldp x10, x11, [sp, #104]\n ldp x12, x13, [sp, #120]\n ldp x14, x15, [sp, #136]\n"
        "ldr x30, [sp, #16]\n ret\n");

static uint64_t at64(const uint8_t *p, uint64_t at) { uint64_t v; memcpy(&v, p + at, 8); return v; }
static uint32_t at32(const uint8_t *p, uint64_t at) { uint32_t v; memcpy(&v, p + at, 4); return v; }
static uint32_t at16(const uint8_t *p, uint64_t at) { uint16_t v; memcpy(&v, p + at, 2); return v; }
static int any(const uint8_t *world, News news) { // has anything been added or removed? as the game looks in 142e42b70
    const uint8_t *queries = (const uint8_t *)(uintptr_t)at64(world, 0x198);
    int32_t number;
    memcpy(&number, (const void *)(uintptr_t)news.query, 4);
    if (!queries || number < 0) return 1; // not known: better run it
    const uint8_t *query = queries + (uint64_t)number * 0x58, *kinds = (const uint8_t *)(uintptr_t)at64(query, 0x30);
    const uint32_t n = kinds ? at32(query, 0x2c) : 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *kind = (const uint8_t *)(uintptr_t)at64(kinds, i * 0x40ull + 0x30);
        const uint32_t which = at16(kinds, i * 0x40ull + 0x38); // of the kind's lists, one for each component; 0xffff: all of its entities count
        if (news.list == ALL || which == 0xffff ? at32(kind, 0x1ec) : at32((const uint8_t *)(uintptr_t)at64(kind, news.list), which * 16ull + 12)) return 1;
    }
    return 0;
}
static int runs_late(uint32_t k, const uint8_t *world, uint64_t now) { // each system runs once per frame, never beside itself
    const uint64_t since = g_last[k] ? now - g_last[k] : 0;
    const uint32_t missed = g_missed[k];
    g_last[k] = now, g_missed[k] = 0;
    __atomic_fetch_add(&g_calls[k], 1, __ATOMIC_RELAXED);
    if (since <= g_late) return 1;
    __atomic_fetch_add(&g_lates[k], 1, __ATOMIC_RELAXED);
    if (missed) return 1;
    for (int r = 0; r < NEWS; r++)
        if (g_news[k][r].query && any(world, g_news[k][r])) { __atomic_fetch_add(&g_asked[k], 1, __ATOMIC_RELAXED); return 1; }
    __atomic_fetch_add(&g_left[k], 1, __ATOMIC_RELAXED);
    return __atomic_load_n(&g_counts_only, __ATOMIC_RELAXED) ? 1 : !(g_missed[k] = 1);
}
__attribute__((used)) int bg3_system_runs(uint32_t k, const uint8_t *world) {
    if (k >= SELDOM) return runs_late(k, world, os_monotonic_ns());
    const uint32_t call = __atomic_fetch_add(&g_calls[k], 1, __ATOMIC_RELAXED);
    if (__atomic_load_n(&g_runs_all, __ATOMIC_RELAXED) || (call + k) % g_every == 0) return 1;
    for (int r = 0; r < NEWS; r++)
        if (g_news[k][r].query && any(world, g_news[k][r])) { __atomic_fetch_add(&g_asked[k], 1, __ATOMIC_RELAXED); return 1; }
    __atomic_fetch_add(&g_left[k], 1, __ATOMIC_RELAXED);
    return 0;
}

static int hook(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at, uint64_t moved, int from, int to) {
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t at[SYSTEMS];
    uint32_t found = 0;
    for (uint32_t i = 0; i < fns; i++)
        for (int k = from; k < to; k++) if (f[i].va == place[k].fn) at[k] = f[i].off, found |= 1u << k;
    int fits = found == (1u << to) - (1u << from);
    for (int k = from; fits && k < to; k++) fits = at[k] + 16 <= code_size && !memcmp(code + at[k], place[k].is, 16);
    if (!fits) {
        fprintf(stderr, "[seldom] the systems aren't what was expected; all run in every frame\n");
        return 0;
    }
    for (int k = from; k < to; k++) {
        const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
        const uint64_t hooked = (uint64_t)(uintptr_t)(bg3_system_rate_hooks + HOOK * k);
        for (int r = 0; r < NEWS; r++) g_news[k][r] = (News){place[k].news[r].query ? place[k].news[r].query + moved : 0, place[k].news[r].list};
        bg3_system_rate_on[k] = runs_at + at[k] + 16;
        memcpy(code + at[k], jump, 8), memcpy(code + at[k] + 8, &hooked, 8);
    }
    return 1;
}
static int no_records(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size) {
    static const uint32_t is[4] = {0xa9bf7bfd, 0xd100a084, 0xf94108c8, 0xaa0403e0};
    static const uint32_t back[3] = {0xf8408490 /* ldr x16, [x4], #8 */, 0x52800011 /* mov w17, #0 */, 0xd65f03c0 /* ret */};
    const Fn *f = (const Fn *)(meta + HEADER);
    for (uint32_t i = 0; i < fns; i++)
        if (f[i].va == RECORDS && f[i].off + (uint64_t)sizeof is <= code_size && !memcmp(code + f[i].off, is, sizeof is)) {
            memcpy(code + f[i].off, back, sizeof back);
            fprintf(stderr, "[seldom] no records for statistics\n");
            return 1;
        }
    fprintf(stderr, "[seldom] the system that makes records for statistics isn't what was expected; it runs\n");
    return 0;
}
int bg3_system_rate_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at, uint64_t moved) {
    const char *e = getenv("BG3_SLOW_SYSTEMS"), *l = getenv("BG3_LATE_SYSTEMS"), *c = getenv("BG3_LATE_COUNT");
    const int every = e ? atoi(e) : 0, late = l ? atoi(l) : 0;
    if (every >= 2 && every <= 10 && hook(meta, fns, code, code_size, runs_at, moved, 0, SELDOM)) {
        g_every = (uint32_t)every;
        for (int k = 0; k < SELDOM; k++) fprintf(stderr, "[seldom] only every %d frames: %s\n", every, place[k].what);
    }
    if (late >= 20 && late <= 100 && hook(meta, fns, code, code_size, runs_at, moved, SELDOM, SYSTEMS)) {
        g_late = (uint64_t)late * 1000000, g_counts_only = c && atoi(c);
        for (int k = SELDOM; k < SYSTEMS; k++) fprintf(stderr, "[late] %s after %d ms: %s\n", g_counts_only ? "counts" : "left out", late, place[k].what);
    }
    const char *r = getenv("BG3_NO_RECORDS");
    const int none = r && atoi(r) == 1 && no_records(meta, fns, code, code_size);
    return g_every || g_late || none;
}
#define TAKE(x) __atomic_exchange_n(&(x), 0, __ATOMIC_RELAXED)
void bg3_system_rate_frame(void) {
    static uint32_t frame;
    static int only;
    if (!g_every && !g_late) return;
    if (!frame) only = (int)g_counts_only;
    __atomic_store_n(&g_runs_all, bg3_ab_off("systems"), __ATOMIC_RELAXED);
    __atomic_store_n(&g_counts_only, only || bg3_ab_off("late"), __ATOMIC_RELAXED);
    if (++frame % 300) return;
    char text[300];
    int l = 0;
    for (int k = 0; g_every && k < SELDOM; k++) l += snprintf(text + l, sizeof text - (size_t)l, "%s %u of %u (%u more had news)", k ? "," : "", TAKE(g_left[k]), TAKE(g_calls[k]), TAKE(g_asked[k]));
    if (g_every) fprintf(stderr, "[seldom] 300 frames; left out:%s\n", text);
    l = 0;
    for (int k = SELDOM; g_late && k < SYSTEMS; k++)
        l += snprintf(text + l, sizeof text - (size_t)l, "%s %u of %u late, %u in all (%u had news)", k > SELDOM ? "," : "", TAKE(g_left[k]), TAKE(g_lates[k]), TAKE(g_calls[k]), TAKE(g_asked[k]));
    if (g_late) fprintf(stderr, "[late] 300 frames; could be left out:%s\n", text);
}
