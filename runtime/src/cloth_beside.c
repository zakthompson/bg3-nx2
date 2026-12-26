// The update of the level is a graph of systems. One that only GameThread may run comes after all before it, and all behind it come after
// it, whether they have to do with each other or not (143b55820). The system that moves clothes and hair shares its work among many threads,
// takes about a ms and more the more people are close by, and ends last of its group. So GameThread stands still until the last piece is
// done, and only then works out the interface, for another ms, which has nothing to do with clothes.
//
//   BG3_CLOTH_BESIDE=1  only the lights of the characters wait for the clothes, not all that comes after them. With BG3_AB=beside:<seconds>
//                       in turns with the game's own order.
//
// Each system has a list of those that it lets go when it is done, and the number of those it waits for itself. Two entries change: that
// of the clothes' system and that of the small one behind it, which notes down what has moved. The lights are the next that say they use
// what the two do, or that they may use anything. The interface says the latter too; that it leaves clothes alone is an assumption, and the
// only one: if there is any other such system between the two, all stays as it is.
//
// One hook is in the update, before its first system starts, when nobody uses the graph. The other is where the game makes a new graph.
#include "cloth_beside.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, AT = 0x10, NODES = 1024 };
enum { AFTER = 0x10, MANY = 0x1c, SYSTEM = 0x20, LEFT = 0x30, WAITS_FOR = 0x34 };   // of a node: those after it, the system, how many it still waits for
enum { ANYTHING = 0x10, ANY_THREAD = 0x11, RUN = 0x18, READS = 0x98, WRITES = 0xc8 }; // of a system
static const uint64_t UPDATE = 0x142d1e1b0, BUILD = 0x143b55820;
static const uint64_t CLOTH = 0x1424830b0, STORE = 0x142b317f0, INTERFACE = 0x14240e980, LIGHTS = 0x142251d60;
static const uint32_t update_code[4] = {0xd1012084 /* sub x4, x4, #0x48 */, 0x910644fc /* add x28, x7, #0x191 */, 0x08dfff96 /* ldarb w22, [x28] */, 0x710002df /* cmp w22, #0 */};
static const uint32_t build_code[4] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */, 0xa9bf388d /* stp x13, x14, [x4, #-16]! */, 0xa9bf3083 /* stp x3, x12, [x4, #-16]! */};
uint64_t bg3_beside_on[2]; // where the update and the making of a graph go on
uint32_t bg3_beside_made = 1; // how many graphs have been made
static uint64_t g_moved;
extern char bg3_beside_update_hook[], bg3_beside_build_hook[];

static uint64_t at64(const uint8_t *p, uint32_t at) { uint64_t v; memcpy(&v, p + at, 8); return v; }
static uint32_t at32(const uint8_t *p, uint32_t at) { uint32_t v; memcpy(&v, p + at, 4); return v; }
static const uint8_t *ptr(const uint8_t *p, uint32_t at) { return (const uint8_t *)(uintptr_t)at64(p, at); }

typedef struct { const uint8_t *node[NODES]; uint16_t at[NODES * 2], todo[NODES]; uint32_t n; uint8_t behind[NODES], behind_lights[NODES]; } Graph; // at: by hash, the place + 1
static int place_of(Graph *g, const uint8_t *node, int add) {
    for (uint32_t i = (uint32_t)(((uint64_t)(uintptr_t)node >> 4) * 0x9e3779b97f4a7c15u >> 40), k = 0; k < NODES * 2; k++) {
        uint16_t *p = &g->at[(i + k) % (NODES * 2)];
        if (*p && g->node[*p - 1] == node) return *p - 1;
        if (*p) continue;
        if (!add || g->n == NODES) return -1;
        g->node[g->n] = node, *p = (uint16_t)++g->n;
        return (int)g->n - 1;
    }
    return -1;
}
static uint32_t after(const uint8_t *node, const uint8_t *const **are) {
    *are = (const uint8_t *const *)(uintptr_t)at64(node, AFTER);
    return *are ? at32(node, MANY) : 0;
}
static int reach(Graph *g, int from, uint8_t *seen) { // all that come after it, itself too. 0: too many
    uint32_t n = 0;
    memset(seen, 0, NODES);
    seen[from] = 1, g->todo[n++] = (uint16_t)from;
    while (n) {
        const uint8_t *const *are;
        const uint32_t many = after(g->node[g->todo[--n]], &are);
        for (uint32_t k = 0; k < many; k++) {
            const int to = place_of(g, are[k], 1);
            if (to < 0) return 0;
            if (!seen[to]) seen[to] = 1, g->todo[n++] = (uint16_t)to;
        }
    }
    return 1;
}
static uint32_t keys(const uint8_t *system, uint32_t set, const uint8_t **are) { // of one of the game's sets of numbers
    *are = ptr(system, set + 0x20);
    const uint32_t n = at32(system, set + 0x2c);
    return *are && n < 4096 ? n : 0;
}
static int common(const uint8_t *a, uint32_t of_a, const uint8_t *b, uint32_t of_b) {
    const uint8_t *x, *y;
    const uint32_t n = keys(a, of_a, &x), m = keys(b, of_b, &y);
    for (uint32_t i = 0; i < n; i++) for (uint32_t k = 0; k < m; k++) if (at32(x, i * 4) == at32(y, k * 4)) return 1;
    return 0;
}
static int shares(const uint8_t *a, const uint8_t *b) { return common(a, WRITES, b, WRITES) || common(a, WRITES, b, READS) || common(a, READS, b, WRITES); }

typedef struct { const uint8_t *world; uint32_t made; const uint8_t **link[2]; uint8_t *next, *lights; } Found; // link: the two entries; next: what they name in the game's order
// NULL: found, or this isn't the client's level (then without links). Else why not.
static const char *find(const uint8_t *world, Found *f, Graph *g) { // g: empty
    const uint8_t *first = ptr(world, 0x68);
    uint8_t *behind = g->behind, *behind_lights = g->behind_lights;
    const Found was = *f;
    f->link[0] = f->link[1] = NULL;
    if (!first) return NULL;
    if (place_of(g, first, 1) < 0 || !reach(g, 0, behind)) return "there are too many systems";
    int cloth = -1, store = -1, interface = -1, lights = -1;
    for (uint32_t i = 0; i < g->n; i++) {
        const uint8_t *system = ptr(g->node[i], SYSTEM);
        const uint64_t run = system ? at64(system, RUN) - g_moved : 0;
        if (run == CLOTH) cloth = (int)i;
        if (run == STORE) store = (int)i;
        if (run == INTERFACE) interface = (int)i;
        if (run == LIGHTS) lights = (int)i;
    }
    if (cloth < 0) return NULL; // the server's
    if (store < 0 || interface < 0 || lights < 0) return "one of the systems is missing";
    // The clothes let go their small one and the next for GameThread only, the small one the latter
    const uint8_t *const *are, *next = NULL;
    const uint8_t **link[2] = {NULL, NULL};
    uint32_t n = after(g->node[cloth], &are);
    int to_store = 0;
    for (uint32_t k = 0; k < n; k++) {
        if (are[k] == g->node[store]) { to_store = 1; continue; }
        if (link[0]) return "the clothes let go more systems than expected";
        next = are[k], link[0] = (const uint8_t **)(uintptr_t)(are + k);
    }
    n = after(g->node[store], &are);
    if (n == 1) link[1] = (const uint8_t **)(uintptr_t)are;
    if (!to_store || !link[1] || are[0] == g->node[cloth] || (link[0] && are[0] != next)) return "the systems at the clothes are linked in another way";
    next = are[0];
    const uint8_t *system = ptr(next, SYSTEM);
    const uint32_t links = link[0] ? 2 : 1;
    if (next == g->node[lights] && was.world == world && was.link[1] && was.link[0] == link[0] && was.link[1] == link[1] && was.lights == next && place_of(g, was.next, 0) >= 0) {
        *f = was; // the new graph was another level's, and in this one the two are changed already
        return NULL;
    }
    if (next == g->node[interface] || next == g->node[lights] || !system || system[ANY_THREAD]) return "another system comes after the clothes";
    if (at32(next, WAITS_FOR) <= links) return "nothing else would start the next one";
    if (!reach(g, place_of(g, next, 0), behind) || !reach(g, lights, behind_lights)) return "there are too many systems";
    if (!behind[lights] || !behind[interface] || behind_lights[interface] || behind_lights[cloth] || behind_lights[store] || behind[cloth] || behind[store]) return "the systems come in another order";
    for (uint32_t i = 0; i < g->n; i++) {
        if (!behind[i] || behind_lights[i] || (int)i == interface) continue;
        system = ptr(g->node[i], SYSTEM);
        if (system && (system[ANYTHING] || shares(system, ptr(g->node[cloth], SYSTEM)) || shares(system, ptr(g->node[store], SYSTEM)))) return "another system needs the clothes before the lights do";
    }
    f->link[0] = link[0], f->link[1] = link[1], f->next = (uint8_t *)(uintptr_t)next, f->lights = (uint8_t *)(uintptr_t)g->node[lights];
    return NULL;
}
static void more(uint8_t *node, int by) { // it waits for so many more, in this update and in those to come
    const uint32_t left = at32(node, LEFT) + (uint32_t)by, all = at32(node, WAITS_FOR) + (uint32_t)by;
    memcpy(node + LEFT, &left, 4), memcpy(node + WAITS_FOR, &all, 4);
}
__attribute__((used)) void bg3_beside_update(const uint8_t *world) { // on the thread that updates this level, before the first system
    static __thread Found f;
    const uint32_t made = __atomic_load_n(&bg3_beside_made, __ATOMIC_ACQUIRE);
    if (f.world != world || f.made != made) {
        static int told;
        Graph *g = calloc(1, sizeof *g);
        const char *why = g ? find(world, &f, g) : "no memory";
        free(g);
        f.world = world, f.made = made;
        if (why) fprintf(stderr, "[beside] the game's order stays: %s\n", why);
        else if (f.link[1] && !told) told = 1, fprintf(stderr, "[beside] GameThread no longer waits for clothes and hair before it works out the interface\n");
        if (why) f.link[0] = f.link[1] = NULL;
    }
    if (!f.link[1]) return;
    // Between two updates each has all it waits for before it again
    if (at32(f.next, LEFT) != at32(f.next, WAITS_FOR) || at32(f.lights, LEFT) != at32(f.lights, WAITS_FOR)) return;
    uint8_t *to = bg3_ab_off("beside") ? f.next : f.lights, *from = to == f.next ? f.lights : f.next;
    for (int i = 0; i < 2; i++)
        if (f.link[i] && *f.link[i] == from) *f.link[i] = to, more(from, -1), more(to, 1);
}

#ifdef __APPLE__
#define SYM(s) "_" s
#define ADDR(r, s) "adrp " r ", _" s "@PAGE\n add " r ", " r ", _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define ADDR(r, s) "adrp " r ", " s "\n add " r ", " r ", :lo12:" s "\n"
#endif
// The game's registers are in x0 to x15, x4 is its stack; at the beginning of these two functions nothing is in its v0 to v15. x16, x17, x22
// and x23 are free. The comparison is the last before going on, as the branch that follows it needs its result.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_beside_update_hook") "\n" SYM("bg3_beside_update_hook") ":\n"
        "sub sp, sp, #144\n stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n stp x8, x9, [sp, #64]\n"
        "stp x10, x11, [sp, #80]\n stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n str x30, [sp, #128]\n"
        "mov x0, x7\n bl " SYM("bg3_beside_update") "\n"
        "ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n ldp x8, x9, [sp, #64]\n"
        "ldp x10, x11, [sp, #80]\n ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n ldr x30, [sp, #128]\n add sp, sp, #144\n"
        ADDR("x16", "bg3_beside_on") "ldr x16, [x16]\n"
        "sub x4, x4, #0x48\n add x28, x7, #0x191\n ldarb w22, [x28]\n cmp w22, #0\n br x16\n"
        ".globl " SYM("bg3_beside_build_hook") "\n" SYM("bg3_beside_build_hook") ":\n"
        ADDR("x16", "bg3_beside_made") "1: ldaxr w17, [x16]\n add w17, w17, #1\n stlxr w22, w17, [x16]\n cbnz w22, 1b\n"
        "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n"
        ADDR("x16", "bg3_beside_on") "ldr x16, [x16, #8]\n br x16\n");

int bg3_cloth_beside_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at, uint64_t moved) {
    const char *e = getenv("BG3_CLOTH_BESIDE");
    if (!e || !atoi(e)) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t update = 0, build = 0;
    for (uint32_t i = 0; i < fns; i++) {
        if (f[i].va == UPDATE) update = f[i].off + (uint64_t)AT;
        if (f[i].va == BUILD) build = f[i].off + 1ull; // + 1: found
    }
    if (!update || !build-- || update + 16 > code_size || build + 16 > code_size || memcmp(code + update, update_code, 16) || memcmp(code + build, build_code, 16)) {
        fprintf(stderr, "[beside] the update isn't what was expected; its order stays as it was\n");
        return 0;
    }
    g_moved = moved, bg3_beside_on[0] = runs_at + update + 16, bg3_beside_on[1] = runs_at + build + 16;
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t to[2] = {(uint64_t)(uintptr_t)bg3_beside_update_hook, (uint64_t)(uintptr_t)bg3_beside_build_hook};
    memcpy(code + update, jump, 8), memcpy(code + update + 8, &to[0], 8);
    memcpy(code + build, jump, 8), memcpy(code + build + 8, &to[1], 8);
    return 1;
}
