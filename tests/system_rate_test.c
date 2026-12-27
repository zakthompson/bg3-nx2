// The hooks that leave out systems: stand-ins that begin like the game's and count their runs.
#include "../platform/os/os.h"
#include "../runtime/src/system_rate.c"
#include <assert.h>

static int g_off, g_late_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "systems") ? g_off : !strcmp(name, "late") && g_late_off; }
static uint64_t g_stack[64], g_world[0x400 / 8], g_queries[4 * 0x58 / 8], g_kinds[2 * 0x40 / 8], g_runs;
static uint32_t g_kind[2][0x2a0 / 4], g_numbers[2], g_added[3 * 4], g_removed[3 * 4];
static uint64_t g_at[SYSTEMS];

// Calls it as the game does: the return address on the game's stack, too; it comes back in x16, with 0 in w17. All that the game wants to keep has to be the same afterwards.
static int runs(int k) {
    const uint64_t before = g_runs;
    uint64_t keep[7] = {g_at[k], (uint64_t)(uintptr_t)(g_stack + 40), (uint64_t)(uintptr_t)g_world, (uint64_t)(uintptr_t)&g_runs};
    __asm__ volatile("mov x9, %0\n mov x20, x9\n ldp x16, x4, [x9]\n ldp x6, x10, [x9, #16]\n mov x21, sp\n"
                     "mov x3, #103\n mov x5, #105\n mov x12, #112\n mov x13, #113\n mov x14, #114\n mov x15, #115\n mov x7, #107\n mov x2, #102\n"
                     "mov x23, #77\n str x23, [x4, #-8]!\n blr x16\n sub x16, x16, #77\n orr x16, x16, x17\n mov x17, sp\n sub x17, x17, x21\n orr x16, x16, x17\n str x16, [x20, #32]\n"
                     "sub x3, x3, #103\n sub x5, x5, #105\n sub x12, x12, #112\n sub x13, x13, #113\n sub x14, x14, #114\n sub x15, x15, #115\n"
                     "orr x3, x3, x5\n orr x3, x3, x12\n orr x3, x3, x13\n orr x3, x3, x14\n orr x3, x3, x15\n str x3, [x20, #40]\n str x4, [x20, #48]\n"
                     :: "r"(keep) : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x20", "x21", "x22",
                     "x23", "x27", "x28", "x30", "cc", "memory");
    assert(!keep[4] && !keep[5] && keep[6] == (uint64_t)(uintptr_t)(g_stack + 40));
    return (int)(g_runs - before);
}
int main(void) {
    static uint8_t meta[HEADER + (SYSTEMS + 1) * sizeof(Fn)];
    enum { SIZE = 0x4000, STEP = 0x400 };
    Fn f[SYSTEMS + 1] = {{0x140001000, 0, 0}};
    for (int k = 0; k < SYSTEMS; k++) f[k + 1] = (Fn){place[k].fn, (uint32_t)(STEP * (k + 1)), 0};
    memcpy(meta + HEADER, f, sizeof f);
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    uint8_t *w = code.rw;
    const uint64_t at = (uint64_t)(uintptr_t)code.exec, moved = (uint64_t)(uintptr_t)g_numbers - place[1].news[0].query;
    memset(w, 0, SIZE);
    setenv("BG3_SLOW_SYSTEMS", "3", 1);
    assert(!bg3_system_rate_code(meta, SYSTEMS + 1, w, SIZE, at, moved) && !w[STEP]); // something else is there
    const uint32_t count[] = {0xf9400150 /* ldr x16, [x10] */, 0x91000610 /* add x16, x16, #1 */, 0xf9000150 /* str x16, [x10] */};
    for (int k = 0; k < SYSTEMS; k++) {
        uint8_t *p = w + STEP * (k + 1);
        memcpy(p, place[k].is, 16);
        // the rest: counts, takes back what the beginning put on both stacks, and returns
        const uint32_t end[SYSTEMS][3] = {{0xa8c13c8e /* ldp x14, x15, [x4], #16 */, 0xf8408485 /* ldr x5, [x4], #8 */, 0xd503201f},
                                          {0x9100a084 /* add x4, x4, #0x28 */, 0xd503201f, 0xd503201f}, {0xa8c13083 /* ldp x3, x12, [x4], #16 */, 0xa8c1388d /* ldp x13, x14, [x4], #16 */, 0xa8c1148f /* ldp x15, x5, [x4], #16 */},
                                          {0x9100a084, 0xd503201f, 0xd503201f}, {0x9100a084, 0xd503201f, 0xd503201f}, {0x9100a084, 0xd503201f, 0xd503201f}};
        const uint32_t back[] = {0xa8c17bfd /* ldp x29, x30, [sp], #16 */, 0xf8408490 /* ldr x16, [x4], #8 */, 0x52800011 /* mov w17, #0 */, 0xd65f03c0 /* ret */};
        memcpy(p + 0x10, count, 12), memcpy(p + 0x1c, end[k], 12), memcpy(p + 0x28, back, 16);
        g_at[k] = at + STEP * (uint64_t)(k + 1);
    }
    unsetenv("BG3_SLOW_SYSTEMS");
    assert(!bg3_system_rate_code(meta, SYSTEMS + 1, w, SIZE, at, moved)); // nobody asked for it
    setenv("BG3_SLOW_SYSTEMS", "1", 1);
    assert(!bg3_system_rate_code(meta, SYSTEMS + 1, w, SIZE, at, moved));
    setenv("BG3_SLOW_SYSTEMS", "3", 1);
    assert(!bg3_system_rate_code(meta, SELDOM, w, SIZE, at, moved) && !memcmp(w + STEP, place[0].is, 16)); // one isn't there
    assert(bg3_system_rate_code(meta, SYSTEMS + 1, w, SIZE, at, moved) && memcmp(w + STEP, place[0].is, 16));
    for (int k = SELDOM; k < SYSTEMS; k++) assert(!memcmp(w + STEP * (k + 1), place[k].is, 16)); // the others only when asked for
    unsetenv("BG3_SLOW_SYSTEMS"), setenv("BG3_LATE_SYSTEMS", "19", 1), g_every = 0;
    assert(!bg3_system_rate_code(meta, SYSTEMS + 1, w, SIZE, at, moved) && !g_late);
    setenv("BG3_LATE_SYSTEMS", "50", 1);
    assert(!bg3_system_rate_code(meta, SYSTEMS, w, SIZE, at, moved) && !g_late);
    assert(bg3_system_rate_code(meta, SYSTEMS + 1, w, SIZE, at, moved) && g_late == 50000000 && !g_counts_only && memcmp(w + STEP * SYSTEMS, place[SYSTEMS - 1].is, 16));
    g_every = 3;
    assert(!os_code_seal(&code));

    // Two queries, numbers 1 and 3. The first finds nothing in two kinds of things, the second knows of no kinds at all.
    assert(g_news[1][0].query == (uint64_t)(uintptr_t)g_numbers && g_news[1][3].list == REMOVED && g_news[1][5].query && !g_news[0][0].query && g_news[2][1].list == ALL && !g_news[2][2].query);
    memset(g_news, 0, sizeof g_news);
    g_numbers[0] = 1, g_numbers[1] = 3;
    g_news[1][0] = (News){(uint64_t)(uintptr_t)g_numbers, ADDED}, g_news[1][NEWS - 1] = (News){(uint64_t)(uintptr_t)&g_numbers[1], REMOVED};
    g_world[0x198 / 8] = 0;
    assert(runs(2) + runs(2) + runs(2) == 1); // this one asks for no news here
    for (int i = 0; i < 6; i++) assert(runs(1)); // not known whether there is a request
    g_world[0x198 / 8] = (uint64_t)(uintptr_t)g_queries;
    g_queries[(0x58 + 0x30) / 8] = (uint64_t)(uintptr_t)g_kinds, ((uint32_t *)g_queries)[(0x58 + 0x2c) / 4] = 2;
    for (int i = 0; i < 2; i++) {
        g_kinds[(i * 0x40 + 0x30) / 8] = (uint64_t)(uintptr_t)g_kind[i], g_kinds[(i * 0x40 + 0x38) / 8] = i ? 0xabcd0002 : 0xffff; // the first counts all, the second has its list 2
        const uint64_t lists[2] = {(uint64_t)(uintptr_t)g_added, (uint64_t)(uintptr_t)g_removed};
        memcpy((uint8_t *)g_kind[i] + ADDED, &lists[0], 8), memcpy((uint8_t *)g_kind[i] + REMOVED, &lists[1], 8);
    }
    g_kind[1][0x1ec / 4] = 5, g_added[4 + 3] = 1, g_removed[2 * 4 + 3] = 1; // no news: entities that were there before, another list, and removed ones that nobody asks for
    for (int k = 0; k < SELDOM; k++) g_calls[k] = g_left[k] = g_asked[k] = 0;
    for (int frame = 0; frame < 9; frame++) {
        const int a = runs(0), b = runs(1), c = runs(2);
        assert(a == (frame % 3 == 0) && b == (frame % 3 == 2) && c == (frame % 3 == 1)); // each in another frame
    }
    assert(g_left[0] == 6 && g_left[1] == 6 && g_left[2] == 6 && !g_asked[1]);
    g_added[2 * 4 + 3] = 1; // something has been added
    for (int i = 0; i < 3; i++) assert(runs(1));
    g_added[2 * 4 + 3] = 0, g_kind[0][0x1ec / 4] = 1; // a new kind with everything in it
    for (int i = 0; i < 3; i++) assert(runs(1));
    g_kind[0][0x1ec / 4] = 0;
    assert(runs(1) + runs(1) + runs(1) == 1);
    g_news[1][0].list = REMOVED; // and now what has been removed counts
    for (int i = 0; i < 3; i++) assert(runs(1));
    g_news[1][0].list = ALL, g_removed[2 * 4 + 3] = 0; // all of the entities, whatever the lists say
    for (int i = 0; i < 3; i++) assert(runs(1));
    assert(g_asked[1] == 8 && !runs(0) + !runs(0) + !runs(0) == 2); // this one has none
    g_off = 1, bg3_system_rate_frame();
    for (int i = 0; i < 4; i++) assert(runs(0) && runs(1)); // as the game does it
    g_off = 0;
    for (int i = 1; i < 300; i++) bg3_system_rate_frame();
    assert(!g_calls[0] && !g_left[1] && !g_asked[1] && runs(0) + runs(0) + runs(0) == 1);
    // Those of late frames: only when late, never twice in a row, and not with news.
    g_added[2 * 4 + 3] = 0, memset(g_calls, 0, sizeof g_calls);
    for (int k = SELDOM; k < SYSTEMS; k++) {
        assert(runs(k) && runs(k)); // the first, and one that is in time
#define LATE(k) (g_last[k] = os_monotonic_ns() - 60000000)
        LATE(k), assert(!runs(k));
        LATE(k), assert(runs(k));
        LATE(k), assert(!runs(k) && runs(k));
        assert(g_calls[k] == 6 && g_lates[k] == 3 && g_left[k] == 2 && !g_asked[k]);
        g_news[k][NEWS - 1] = (News){(uint64_t)(uintptr_t)g_numbers, ADDED}, g_added[2 * 4 + 3] = 1;
        LATE(k), assert(runs(k) && g_asked[k] == 1 && g_left[k] == 2);
        g_added[2 * 4 + 3] = 0;
        LATE(k), assert(!runs(k));
        g_late_off = 1, bg3_system_rate_frame();
        for (int i = 0; i < 3; i++) LATE(k), assert(runs(k)); // only counted
        assert(g_left[k] == 5 && g_lates[k] == 8); // the first of them comes after one that was left out
        g_late_off = 0, bg3_system_rate_frame();
        LATE(k), assert(!runs(k));
    }
    // The records for the statistics: the function returns at once, whatever the other options are, and only if it begins as expected.
    OsCode more;
    assert(!os_code_alloc(&more, SIZE));
    uint8_t *m = more.rw;
    const Fn records[2] = {{0x140001000, 0, 0}, {RECORDS, STEP, 0}};
    memcpy(meta + HEADER, records, sizeof records), memset(m, 0, SIZE);
    unsetenv("BG3_LATE_SYSTEMS"), setenv("BG3_NO_RECORDS", "1", 1), g_every = 0, g_late = 0;
    assert(!bg3_system_rate_code(meta, 2, m, SIZE, (uint64_t)(uintptr_t)more.exec, moved) && !m[STEP]); // something else is there
    memcpy(m + STEP, w + STEP * 5, STEP), memcpy(m + STEP, place[4].is, 16); // begins like this one
    assert(!bg3_system_rate_code(meta, 1, m, SIZE, (uint64_t)(uintptr_t)more.exec, moved) && !memcmp(m + STEP, place[4].is, 16)); // it isn't there
    setenv("BG3_NO_RECORDS", "0", 1);
    assert(!bg3_system_rate_code(meta, 2, m, SIZE, (uint64_t)(uintptr_t)more.exec, moved) && !memcmp(m + STEP, place[4].is, 16));
    setenv("BG3_NO_RECORDS", "1", 1);
    assert(bg3_system_rate_code(meta, 2, m, SIZE, (uint64_t)(uintptr_t)more.exec, moved) && memcmp(m + STEP, place[4].is, 16));
    assert(!os_code_seal(&more));
    g_at[0] = (uint64_t)(uintptr_t)more.exec + STEP;
    for (int i = 0; i < 3; i++) assert(!runs(0));
    puts("ok");
    return 0;
}
