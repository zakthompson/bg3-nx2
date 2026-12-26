// The order of the systems in an update: a graph like the game's, whether the clothes' two links go to the right place and back, whether
// each system still runs once and after all it needs, and in which cases everything stays as it was.
#include "../platform/os/os.h"
#include "../runtime/src/cloth_beside.c"
#include <assert.h>

static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "beside") && g_off; }

enum { ROOT, LINK, CLOTHES, SOUND, STORES, PROFILE, REQUEST, UI, FADE, LIGHT, CULL, N };
static uint8_t g_world[0x200], g_node[N][0x40], g_system[N][0x100];
static const uint8_t *g_links[N][8];
static uint32_t g_reads[N][2], g_writes[N][2];
static void put64(uint8_t *p, uint32_t at, const void *v) { const uint64_t a = (uint64_t)(uintptr_t)v; memcpy(p + at, &a, 8); }
static void put32(uint8_t *p, uint32_t at, uint32_t v) { memcpy(p + at, &v, 4); }
static void uses(int i, uint32_t reads, uint32_t writes) { // 0: nothing
    g_reads[i][0] = 1000 + (uint32_t)i, g_reads[i][1] = reads, g_writes[i][0] = 2000 + (uint32_t)i, g_writes[i][1] = writes;
    put64(g_system[i], READS + 0x20, g_reads[i]), put32(g_system[i], READS + 0x2c, reads ? 2 : 1);
    put64(g_system[i], WRITES + 0x20, g_writes[i]), put32(g_system[i], WRITES + 0x2c, writes ? 2 : 1);
}
static void link_to(int from, int to) {
    const uint32_t n = at32(g_node[from], MANY);
    g_links[from][n] = g_node[to], put32(g_node[from], MANY, n + 1);
    put32(g_node[to], WAITS_FOR, at32(g_node[to], WAITS_FOR) + 1), put32(g_node[to], LEFT, at32(g_node[to], WAITS_FOR));
}
static void build(void) { // as the game does; those that only GameThread may run: PROFILE, UI, LIGHT, CULL
    static const uint64_t run[N] = {[LINK] = 0x1427ee140, [CLOTHES] = CLOTH, [SOUND] = 0x14292b930, [STORES] = STORE, [PROFILE] = 0x142725520, [UI] = INTERFACE, [LIGHT] = LIGHTS};
    memset(g_world, 0, sizeof g_world), memset(g_node, 0, sizeof g_node), memset(g_system, 0, sizeof g_system);
    for (int i = 0; i < N; i++) {
        put64(g_node[i], AFTER, g_links[i]);
        if (i == ROOT) continue; // it has no system
        put64(g_node[i], SYSTEM, g_system[i]), put64(g_system[i], RUN, (void *)(uintptr_t)(run[i] + g_moved));
        g_system[i][ANY_THREAD] = i != PROFILE && i != UI && i != LIGHT && i != CULL, g_system[i][ANYTHING] = i == UI || i == LIGHT;
        uses(i, 0, 0);
    }
    uses(CLOTHES, 7, 8), uses(STORES, 8, 9);
    link_to(ROOT, LINK), link_to(ROOT, SOUND), link_to(LINK, CLOTHES), link_to(CLOTHES, STORES);
    link_to(CLOTHES, PROFILE), link_to(SOUND, PROFILE), link_to(STORES, PROFILE);
    link_to(PROFILE, REQUEST), link_to(PROFILE, UI), link_to(REQUEST, UI), link_to(UI, FADE), link_to(UI, LIGHT), link_to(FADE, LIGHT), link_to(LIGHT, CULL);
    put64(g_world, 0x68, g_node[ROOT]);
    bg3_beside_made++;
}
static int g_place[N];
static void update(const int *late) { // runs all as the game does, those in `late` as late as they may
    int ready[N] = {ROOT}, n = 1, done = 0;
    while (n) {
        int k = 0;
        for (int i = 0; i < n; i++) if (!late[ready[i]]) { k = i; break; }
        const int me = ready[k];
        ready[k] = ready[--n];
        g_place[me] = done++, put32(g_node[me], LEFT, at32(g_node[me], WAITS_FOR));
        for (uint32_t i = 0; i < at32(g_node[me], MANY); i++) {
            uint8_t *to = (uint8_t *)(uintptr_t)g_links[me][i];
            const uint32_t left = at32(to, LEFT) - 1;
            put32(to, LEFT, left);
            if (!left) ready[n++] = (int)((to - g_node[0]) / (long)sizeof g_node[0]);
        }
    }
    assert(done == N); // each once
    assert(g_place[LINK] < g_place[CLOTHES] && g_place[CLOTHES] < g_place[STORES] && g_place[STORES] < g_place[LIGHT] && g_place[SOUND] < g_place[PROFILE] &&
           g_place[PROFILE] < g_place[UI] && g_place[UI] < g_place[FADE] && g_place[FADE] < g_place[LIGHT] && g_place[LIGHT] < g_place[CULL]);
}
static const int slow[N] = {[CLOTHES] = 1, [STORES] = 1};
static int beside(void) { // is the interface done before the clothes, if those take long?
    update(slow);
    return g_place[UI] < g_place[CLOTHES];
}
static void stays(void) { // the game's own order, and nothing written
    static uint8_t node[N][0x40];
    static const uint8_t *links[N][8];
    memcpy(node, g_node, sizeof node), memcpy(links, g_links, sizeof links);
    bg3_beside_update(g_world);
    assert(!memcmp(node, g_node, sizeof node) && !memcmp(links, g_links, sizeof links) && !beside());
}

static uint64_t g_code, g_stack[16];
static uint64_t call(uint64_t at, const uint8_t *world) { // with w22 in the end, and the flags
    register uint64_t x0 __asm__("x0") = 0, x1 __asm__("x1") = 1, x2 __asm__("x2") = 2, x3 __asm__("x3") = 3, x4 __asm__("x4") = (uint64_t)(uintptr_t)(g_stack + 16);
    register uint64_t x5 __asm__("x5") = 5, x6 __asm__("x6") = 6, x7 __asm__("x7") = (uint64_t)(uintptr_t)world, x8 __asm__("x8") = 8, x9 __asm__("x9") = 9, x10 __asm__("x10") = 10;
    register uint64_t x11 __asm__("x11") = 11, x12 __asm__("x12") = 12, x13 __asm__("x13") = 13, x14 __asm__("x14") = 14, x15 __asm__("x15") = 15, x22 __asm__("x22") = at;
    __asm__ volatile("blr x22\n cset w23, eq\n orr x22, x22, x23, lsl #32" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7), "+r"(x8), "+r"(x9), "+r"(x10),
                     "+r"(x11), "+r"(x12), "+r"(x13), "+r"(x14), "+r"(x15), "+r"(x22)
                     :: "x16", "x17", "x23", "x28", "x30", "cc", "memory", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24",
                        "v25", "v26", "v27", "v28", "v29", "v30", "v31");
    const uint64_t kept[] = {x0, x1, x2, x3, x5, x6, x7, x8, x9, x10, x11, x12, x13, x14, x15}, want[] = {0, 1, 2, 3, 5, 6, (uint64_t)(uintptr_t)world, 8, 9, 10, 11, 12, 13, 14, 15};
    assert(!memcmp(kept, want, sizeof want) && x4 == (uint64_t)(uintptr_t)(g_stack + 16));
    return x22;
}
int main(void) {
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    Fn *f = (Fn *)(meta + HEADER);
    f[0] = (Fn){UPDATE, 0x100, 0}, f[1] = (Fn){BUILD, 0x200, 0};
    OsCode code;
    assert(!os_code_alloc(&code, 0x4000));
    const uint64_t at = (uint64_t)(uintptr_t)code.exec;
    uint32_t *u = (uint32_t *)(void *)(code.rw + 0x100), *b = (uint32_t *)(void *)(code.rw + 0x200);
    memcpy(u, build_code, 16); // the same beginning
    memcpy(b, build_code, 16);
    // What brings the stacks back: ldp x3, x12, [x4], #16; ldp x13, x14, [x4], #16; ldp x15, x5, [x4], #16; ldp x29, x30, [sp], #16; ret
    static const uint32_t end[5] = {0xa8c13083, 0xa8c1388d, 0xa8c1148f, 0xa8c17bfd, 0xd65f03c0};
    u[8] = 0x91012084; // add x4, x4, #0x48
    memcpy(u + 9, end, sizeof end), memcpy(b + 4, end, sizeof end);
    assert(!bg3_cloth_beside_code(meta, 2, code.rw, 0x4000, at, 0x10000)); // nobody asked for it
    setenv("BG3_CLOTH_BESIDE", "1", 1);
    assert(!bg3_cloth_beside_code(meta, 2, code.rw, 0x4000, at, 0x10000)); // something else is there
    memcpy(u + 4, update_code, 16);
    assert(!bg3_cloth_beside_code(meta, 1, code.rw, 0x4000, at, 0x10000)); // one is missing
    assert(bg3_cloth_beside_code(meta, 2, code.rw, 0x4000, at, 0x10000) && !os_code_seal(&code));
    g_code = at;

    // Through the hooks: the update changes the order, a new graph is looked at again, and the flags are those of the comparison
    build();
    assert(!beside());
    assert(call(g_code + 0x100, g_world) == 1ull << 32); // the byte at +0x191 is 0
    assert(beside() && beside());
    g_world[0x191] = 1;
    assert(call(g_code + 0x100, g_world) == 1);
    const uint32_t made = bg3_beside_made;
    call(g_code + 0x200, g_world);
    assert(bg3_beside_made == made + 1);
    call(g_code + 0x100, g_world); // looked at again, and already changed
    assert(beside());
    g_off = 1, call(g_code + 0x100, g_world), assert(!beside()); // and still knows the way back
    g_off = 0;

    // In turns, with updates in between
    build();
    for (int i = 0; i < 20; i++) g_off = i / 3 % 2, bg3_beside_update(g_world), assert(beside() == !g_off);
    g_off = 0;
    // An update isn't over: nothing is touched
    build(), g_off = 1, bg3_beside_update(g_world), g_off = 0;
    put32(g_node[LIGHT], LEFT, 1), bg3_beside_update(g_world), assert(g_links[STORES][0] == g_node[PROFILE]);
    // The server's level has no clothes
    build(), put64(g_system[CLOTHES], RUN, (void *)0x1000), stays();
    // The interface or the lights are missing
    build(), put64(g_system[UI], RUN, (void *)0x1000), stays();
    build(), put64(g_system[LIGHT], RUN, (void *)0x1000), stays();
    // Another system before the lights uses what the clothes write, or may use anything
    build(), uses(REQUEST, 8, 0), stays();
    build(), uses(FADE, 0, 7), stays();
    build(), g_system[FADE][ANYTHING] = 1, stays();
    build(), uses(FADE, 7, 0), bg3_beside_update(g_world), assert(beside()); // both only read it
    // Nothing else would start the next one
    build(), g_links[SOUND][0] = g_node[UI], put32(g_node[PROFILE], WAITS_FOR, 2), put32(g_node[PROFILE], LEFT, 2), put32(g_node[UI], WAITS_FOR, 3), put32(g_node[UI], LEFT, 3);
    bg3_beside_update(g_world), assert(g_links[STORES][0] == g_node[PROFILE]);
    // No graph yet
    build(), put64(g_world, 0x68, NULL), bg3_beside_update(g_world);
    puts("ok");
}
