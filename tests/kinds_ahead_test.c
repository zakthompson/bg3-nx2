// The walks through the entities: whatever is in the lists, each walk stops at the kinds at which the game's own loop would, in all four functions.
#include "../platform/os/os.h"
#include "../runtime/src/kinds_ahead.c"
#include <assert.h>

static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "kinds") && g_off; }
enum { KINDS = 40, KIND = 0x320 };
static uint8_t g_kind[KINDS][KIND], g_list[KINDS * 64], g_query[0x58], g_walk[0x100];
static uint64_t g_at[WALKS], g_page[4];
static void put64(uint8_t *p, uint32_t at, uint64_t v) { memcpy(p + at, &v, 8); }
static void put32(uint8_t *p, uint32_t at, uint32_t v) { memcpy(p + at, &v, 4); }
static int32_t number(void) { int32_t v; memcpy(&v, g_walk + 0xd8, 4); return v; }
static uint32_t chance(uint32_t of) { static uint64_t s = 88172645463325252ull; s ^= s << 13, s ^= s >> 7, s ^= s << 17; return (uint32_t)(s >> 20) % of; }

static uint32_t head(int k) { // through the head of the loop once: the number of the kind, which it also returns
    register uint64_t x7 __asm__("x7") = (uint64_t)(uintptr_t)g_walk, x9 __asm__("x9") = g_at[k];
    register uint64_t x1 __asm__("x1") = 1, x2 __asm__("x2") = 2, x3 __asm__("x3") = 3, x4 __asm__("x4") = 4, x5 __asm__("x5") = 5, x6 __asm__("x6") = 6, x8 __asm__("x8") = 8;
    register uint64_t x10 __asm__("x10") = 10, x11 __asm__("x11") = 11, x12 __asm__("x12") = 12, x13 __asm__("x13") = 13, x14 __asm__("x14") = 14, x15 __asm__("x15") = 15, x0 __asm__("x0") = 0;
    __asm__ volatile("blr x9" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7), "+r"(x8), "+r"(x9), "+r"(x10), "+r"(x11), "+r"(x12), "+r"(x13), "+r"(x14), "+r"(x15)
                     :: "x16", "x17", "x22", "x23", "x27", "x28", "x30", "cc", "memory");
    const uint32_t got = (uint32_t)(walk[k].reg == 5 ? x5 : x15);
    if (walk[k].reg == 5) x5 = 5; else x15 = 15;
    const uint64_t kept[] = {x1, x2, x3, x4, x5, x6, x7, x8, x10, x11, x12, x13, x14, x15}, want[] = {1, 2, 3, 4, 5, 6, (uint64_t)(uintptr_t)g_walk, 8, 10, 11, 12, 13, 14, 15};
    assert(!memcmp(kept, want, sizeof want) && x0 == g_walk[0xe0] && got == (uint32_t)number());
    return got;
}
static int passes(int k, int32_t i, uint64_t needs) { // the game's first tests
    const uint8_t *kind = g_kind[i];
    int32_t many;
    uint64_t lacks, changed[4];
    memcpy(&many, kind + 0x1ec, 4), memcpy(&lacks, kind + 0x110, 8), memcpy(changed, kind + 0x2f0, 32);
    return many > 0 && !(needs & ~lacks) && (k < 2 || (changed[0] | changed[1] | changed[2] | changed[3]));
}
int main(void) {
    static uint8_t meta[HEADER + (WALKS + 1) * sizeof(Fn)];
    enum { SIZE = 0x4000, STEP = 0x400 };
    Fn f[WALKS + 1] = {{0x140001000, 0, 0}};
    for (int k = 0; k < WALKS; k++) f[k + 1] = (Fn){walk[k].fn, (uint32_t)(STEP * (k + 1)), 0};
    memcpy(meta + HEADER, f, sizeof f);
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    const uint64_t at = (uint64_t)(uintptr_t)code.exec;
    memset(code.rw, 0, SIZE);
    assert(!bg3_kinds_ahead_code(meta, WALKS + 1, code.rw, SIZE, at)); // nobody asked for it
    setenv("BG3_KINDS_AHEAD", "1", 1);
    assert(!bg3_kinds_ahead_code(meta, WALKS + 1, code.rw, SIZE, at)); // something else is there
    for (int k = 0; k < WALKS; k++) {
        const uint32_t loop5[] = {0xb980d8e5, 0x910004a5, 0xb900d8e5, 0x394380e0, 0xd65f03c0}, loop15[] = {0xb980d8ef, 0x910005ef, 0xb900d8ef, 0x394380e0, 0xd65f03c0}; // as in the game, then ret
        memcpy(code.rw + STEP * (k + 1) + walk[k].at, walk[k].reg == 5 ? loop5 : loop15, 20);
        g_at[k] = at + STEP * (uint64_t)(k + 1) + walk[k].at;
    }
    assert(!bg3_kinds_ahead_code(meta, WALKS, code.rw, SIZE, at)); // one is missing
    assert(bg3_kinds_ahead_code(meta, WALKS + 1, code.rw, SIZE, at) && !os_code_seal(&code));

    put64(g_walk, 8, (uint64_t)(uintptr_t)g_query), put64(g_query, 0x30, (uint64_t)(uintptr_t)g_list);
    for (int i = 0; i < KINDS; i++) put64(g_list, (uint32_t)i * 64 + 0x30, (uint64_t)(uintptr_t)g_kind[i]);
    uint32_t stops = 0, over = 0;
    for (int round = 0; round < 40000; round++) {
        const int k = round % WALKS;
        const int32_t n = (int32_t)chance(KINDS + 1);
        const uint64_t needs = chance(3) ? 1ull << chance(64) | 5 : 0;
        const uint32_t few = 1 + chance(12);
        for (int32_t i = 0; i < n; i++) {
            uint8_t *kind = g_kind[i];
            memset(kind, 0, KIND);
            put32(kind, 0x1ec, chance(few) ? 0 : chance(9) ? 1 + chance(1000) : (uint32_t)-3);
            put64(kind, 0x110, chance(4) ? ~0ull : ~(1ull << chance(64)));
            if (chance(2)) kind[0x2f0 + chance(32)] = (uint8_t)(1u << chance(8));
            put64(kind, 0x40, chance(3) ? (uint64_t)(uintptr_t)g_page : 0), put64(kind, 0x148, chance(3) ? (uint64_t)(uintptr_t)g_page : 0);
        }
        put32(g_query, 0x2c, (uint32_t)n), put64(g_walk, 0x20, needs), put32(g_walk, 0xd8, (uint32_t)-1);
        g_off = chance(10) == 0, bg3_kinds_ahead_frame();
        for (int32_t was = -1;;) {
            const int32_t now = (int32_t)head(k);
            assert(now > was && now <= n);
            for (int32_t i = was + 1; i < now; i++) assert(!g_off && !passes(k, i, needs)); // none left out that the game would take
            if (now == n) { over++; break; }
            if (!g_off) assert(passes(k, now, needs));
            stops++, was = now;
        }
        assert((int32_t)head(k) == n + 1 || g_off); // asked again at the end, as the game's would
    }
    assert(stops > 10000 && over == 40000);
    // No query, no list, or already over: only the number goes on
    g_off = 0, bg3_kinds_ahead_frame();
    for (int k = 0; k < WALKS; k++) {
        put32(g_walk, 0xd8, (uint32_t)-1), g_walk[0xe0] = 1, assert(!head(k)), g_walk[0xe0] = 0;
        put64(g_query, 0x30, 0), assert(head(k) == 1), put64(g_walk, 8, 0), assert(head(k) == 2);
        put64(g_walk, 8, (uint64_t)(uintptr_t)g_query), put64(g_query, 0x30, (uint64_t)(uintptr_t)g_list);
    }
    puts("ok");
}
