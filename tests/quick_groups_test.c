// The search for the next group: what it finds is what the game's own loop finds, in each of the four functions.
#include "../platform/os/os.h"
#include "../runtime/src/quick_groups.c"
#include <assert.h>

static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "groups") && g_off; }
enum { MOST = 40, GROUP = 0x400 };
static uint8_t g_search[0x100], g_list[0x60], g_entries[(MOST + 1) * 64], *g_group;
static uint32_t g_seed = 7;
static uint32_t any(uint32_t below) { return g_seed = g_seed * 1664525 + 1013904223, (g_seed >> 8) % below; }
static void put(void *at, uint64_t v, size_t n) { memcpy(at, &v, n); }

static int32_t next(int32_t last, int32_t count, uint64_t need, int changed) { // as the game does it, up to the one that isn't left out, or the end
    for (last++; last < count; last++) {
        const uint8_t *g = g_group + last * GROUP;
        int32_t things;
        uint64_t kinds;
        memcpy(&things, g + 0x1ec, 4), memcpy(&kinds, g + 0x110, 8);
        static const uint8_t none[32];
        if (things > 0 && !(need & ~kinds) && (!changed || memcmp(g + 0x2f0, none, 32))) break;
    }
    return last;
}
static int64_t step(uint64_t code, uint32_t reg) { // one time through the four instructions; what they leave in their register
    register uint64_t x7 __asm__("x7") = (uint64_t)(uintptr_t)g_search, x9 __asm__("x9") = code, x5 __asm__("x5") = 5, x15 __asm__("x15") = 15, x0 __asm__("x0") = 77;
    register uint64_t x1 __asm__("x1") = 1, x2 __asm__("x2") = 2, x3 __asm__("x3") = 3, x14 __asm__("x14") = 14;
    __asm__ volatile("stp x29, x30, [sp, #-16]!\n blr x9\n ldp x29, x30, [sp], #16\n" : "+r"(x7), "+r"(x9), "+r"(x5), "+r"(x15), "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x14)
                     :: "x16", "x17", "x22", "x23", "x27", "x28", "x30", "cc", "memory");
    assert(x7 == (uint64_t)(uintptr_t)g_search && x1 == 1 && x2 == 2 && x3 == 3 && x14 == 14 && x0 == g_search[0xe0]);
    assert(reg == 5 ? x15 == 15 : x5 == 5);
    return (int64_t)(reg == 5 ? x5 : x15);
}
int main(void) {
    static uint8_t meta[HEADER + FUNCTIONS * sizeof(Fn)];
    Fn f[FUNCTIONS];
    enum { SIZE = 0x4000 };
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    const uint64_t runs = (uint64_t)(uintptr_t)code.exec;
    uint8_t *w = (uint8_t *)code.rw;
    const uint32_t nop = 0xd503201f, ret = 0xd65f03c0;
    for (int i = 0; i < SIZE; i += 4) memcpy(w + i, &nop, 4);
    uint64_t at[FUNCTIONS];
    for (uint32_t k = 0; k < FUNCTIONS; k++) {
        const uint32_t r = search[k].reg, head[5] = {0xb980d8e0 | r, 0x91000400 | r << 5 | r, 0xb900d8e0 | r, 0x394380e0, ret};
        f[k] = (Fn){search[k].va, 0x400 * k, 0};
        at[k] = 0x400 * k + 0x20 + 12 * k;
        memcpy(w + at[k], head, sizeof head);
    }
    memcpy(meta + HEADER, f, sizeof f);
    assert(!bg3_quick_groups_code(meta, FUNCTIONS, w, SIZE, runs)); // nobody asked for it
    setenv("BG3_QUICK_GROUPS", "2", 1);
    assert(bg3_quick_groups_code(meta, FUNCTIONS, w, SIZE, runs) == FUNCTIONS);
    assert(!bg3_quick_groups_code(meta, FUNCTIONS, w, SIZE, runs)); // no more to be found
    g_on = bg3_groups_count = 1;
    assert(!os_code_seal(&code));

    assert((g_group = malloc((MOST + 1) * GROUP)));
    const void *list = g_list, *entries = g_entries;
    int found = 0, over = 0;
    for (int round = 0; round < 20000; round++) {
        const int32_t count = (int32_t)any(MOST + 1);
        const uint64_t need = any(4);
        memset(g_entries, 0xff, sizeof g_entries); // nothing behind the last may be used
        for (int i = 0; i < count; i++) {
            uint8_t *g = g_group + i * GROUP;
            put(g_entries + i * 64 + 48, (uint64_t)(uintptr_t)g, 8);
            put(g + 0x1ec, any(4) ? any(3) ? 0 : 0xffffffff : 1 + any(1000), 4), put(g + 0x110, any(8) | (uint64_t)any(2) << 40, 8);
            // The tables: only to be followed if there are things and the number of their entries isn't 0; else they lead nowhere.
            static uint64_t table[4] = {0x123450, 0, 0x77, 0};
            int32_t things;
            memcpy(&things, g + 0x1ec, 4);
            const uint32_t pages = any(3);
            put(g + 0x144, pages, 4);
            for (int t = 0x138; t <= 0x148; t += 0x10) put(g + t, things > 0 && pages ? any(4) ? (uint64_t)(uintptr_t)&table[any(4)] : 0 : 0x5550, 8);
            memset(g + 0x2f0, 0, 32);
            if (any(2)) g[0x2f0 + any(32)] = 1;
        }
        put(g_list + 0x2c, (uint64_t)count, 4), put(g_list + 0x30, (uint64_t)(uintptr_t)entries, 8);
        put(g_search + 8, (uint64_t)(uintptr_t)list, 8), put(g_search + 0x20, need, 8), put(g_search + 0xd8, 0xffffffff, 4), g_search[0xe0] = 0;
        const int k = round % FUNCTIONS;
        g_off = round % 10 == 9, bg3_groups_on = !g_off;
        for (int32_t last = -1; last < count;) {
            int32_t now;
            const int64_t got = step(runs + at[k], search[k].reg);
            memcpy(&now, g_search + 0xd8, 4);
            assert(now == got);
            const int32_t want = g_off ? last + 1 : next(last, count, need, k >= 2);
            assert(got == want);
            last = want, found += want < count, over += want == count;
        }
        // Over, no list, a list without groups: as the game does it.
        int32_t one;
        put(g_search + 0xd8, 0xffffffff, 4), g_search[0xe0] = 1, assert(step(runs + at[k], search[k].reg) == 0);
        g_search[0xe0] = 0, put(g_search + 8, 0, 8), assert(step(runs + at[k], search[k].reg) == 1);
        put(g_search + 8, (uint64_t)(uintptr_t)list, 8), put(g_list + 0x30, 0, 8), assert(step(runs + at[k], search[k].reg) == 2);
        memcpy(&one, g_search + 0xd8, 4), assert(one == 2);
    }
    assert(found > 1000 && over > 1000 && bg3_groups_counts[0][3] > 1000 && bg3_groups_counts[3][3] > 1000);
    for (int i = 0; i < 300; i++) bg3_quick_groups_frame();
    assert(!bg3_groups_counts[0][3]);
    free(g_group);
    puts("ok");
}
