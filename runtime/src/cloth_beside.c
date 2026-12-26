// The update of the level is a graph of systems. One that only GameThread may run comes after all before it, and all behind it come after
// it, whether they have to do with each other or not (143b55820). The system that moves clothes and hair shares its work among many threads,
// takes about a ms and more the more people are close by, and ends last of its group. So GameThread stands still until the last piece is
// done, and only then works out the interface, for another ms, which has nothing to do with clothes.
//
//   BG3_CLOTH_BESIDE=1  what comes after the clothes only waits for them if it has to do with them. With BG3_AB=beside:<seconds> in turns
//                       with the game's own order.
//   BG3_CLOTH_BESIDE=2  the same for which sounds are muffled, where sounds are, and what no longer takes part in the physics.
//
// Each system has a list of those that it lets go when it is done, and the number of those it waits for itself. In the lists of these
// systems one entry changes: from the next one for GameThread only to the first that says it uses what they do, or that it may use
// anything. The interface says the latter too; that it leaves these things alone is an assumption, and the only one. The clothes then are
// waited for by the lights of the characters. If something isn't as expected, all stays as it is.
//
// While GameThread waits it helps with what is queued for the others, and so it took the clothes itself in 4 of 10 frames, and was busy
// with them when it could have gone on. So it doesn't help as long as one of the long ones is queued and nobody has begun with it.
//
// Three hooks: in the update, before its first system starts, when nobody uses the graph; where the update begins to help; and where the
// game makes a new graph.
#include "cloth_beside.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, AT = 0x10, AT_HELP = 0x27c, NO_HELP = 0x424, NODES = 1024, LINKS = 16 };
enum { AFTER = 0x10, MANY = 0x1c, SYSTEM = 0x20, LEFT = 0x30, WAITS_FOR = 0x34 };   // of a node: those after it, the system, how many it still waits for
enum { ANYTHING = 0x10, ANY_THREAD = 0x11, RUN = 0x18, READS = 0x98, WRITES = 0xc8 }; // of a system
static const uint64_t UPDATE = 0x142d1e1b0, BUILD = 0x143b55820;
static const uint64_t INTERFACE = 0x14240e980;
enum { CLOTH, STORE, MUFFLED, SOUNDS, NO_PHYSICS, FREE };
static const uint64_t lets_go[FREE] = {[CLOTH] = 0x1424830b0, [STORE] = 0x142b317f0 /* notes down which clothes have moved */, [MUFFLED] = 0x14292b930, [SOUNDS] = 0x1428b8630, [NO_PHYSICS] = 0x142b23230};
static const uint32_t update_code[4] = {0xd1012084 /* sub x4, x4, #0x48 */, 0x910644fc /* add x28, x7, #0x191 */, 0x08dfff96 /* ldarb w22, [x28] */, 0x710002df /* cmp w22, #0 */};
static const uint32_t build_code[4] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */, 0xa9bf388d /* stp x13, x14, [x4, #-16]! */, 0xa9bf3083 /* stp x3, x12, [x4, #-16]! */};
static const uint32_t help_code[4] = {0x9105607c /* add x28, x3, #0x158 */, 0x53000b9b /* ubfx w27, w28, #0, #3 */, 0x3500d6db /* cbnz w27 */, 0xc8dfff80 /* ldar x0, [x28] */};
static const uint32_t no_help_code[2] = {0x9105a07c /* add x28, x3, #0x168 */, 0x5300079b /* ubfx w27, w28, #0, #2 */};
uint64_t bg3_beside_on[4]; // where the update and the making of a graph go on, where the helping does, and where the update looks again
struct { const uint8_t *world; const uint32_t *left[2]; } bg3_beside_hold; // while one of these numbers is 0 whoever updates this level doesn't help
uint32_t bg3_beside_made = 1; // how many graphs have been made
static uint64_t g_moved;
static int g_how;
extern char bg3_beside_update_hook[], bg3_beside_build_hook[], bg3_beside_help_hook[];

static uint64_t at64(const uint8_t *p, uint32_t at) { uint64_t v; memcpy(&v, p + at, 8); return v; }
static uint32_t at32(const uint8_t *p, uint32_t at) { uint32_t v; memcpy(&v, p + at, 4); return v; }
static const uint8_t *ptr(const uint8_t *p, uint32_t at) { return (const uint8_t *)(uintptr_t)at64(p, at); }

typedef struct { const uint8_t *node[NODES]; uint16_t at[NODES * 2], todo[NODES]; uint32_t n; uint8_t behind[NODES], needs[NODES], after[NODES]; } Graph; // at: by hash, the place + 1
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

typedef struct { const uint8_t **link; uint8_t *of, *to; } Link; // link: the entry; of: whose list it is in; to: what it names in the new order
typedef struct { const uint8_t *world; uint32_t made, n; uint8_t *next; Link link[LINKS]; const uint32_t *left[2]; } Found; // next: what all of them name in the game's order

static void more(uint8_t *node, int by) { // it waits for so many more, in this update and in those to come
    const uint32_t left = at32(node, LEFT) + (uint32_t)by, all = at32(node, WAITS_FOR) + (uint32_t)by;
    memcpy(node + LEFT, &left, 4), memcpy(node + WAITS_FOR, &all, 4);
}
static void order(const Found *f, int own) { // own: the game's
    for (uint32_t i = 0; i < f->n; i++) {
        uint8_t *from = own ? f->link[i].to : f->next, *to = own ? f->next : f->link[i].to;
        if (*f->link[i].link == from) *f->link[i].link = to, more(from, -1), more(to, 1);
    }
}
static int rests(const uint8_t *node) { return at32(node, LEFT) == at32(node, WAITS_FOR); } // between two updates each has all it waits for before it again

static int still_there(Graph *g, const Found *f) { // are the entries we know in this graph, too? (the new one was another level's)
    if (place_of(g, f->next, 0) < 0 || !rests(f->next)) return 0;
    for (uint32_t i = 0; i < f->n; i++) {
        const uint8_t *const *are;
        if (place_of(g, f->link[i].of, 0) < 0 || place_of(g, f->link[i].to, 0) < 0 || !rests(f->link[i].to)) return 0;
        const uint32_t n = after(f->link[i].of, &are);
        const uint8_t *const *link = (const uint8_t *const *)(uintptr_t)f->link[i].link;
        if (link < are || link >= are + n || (*link != f->next && *link != f->link[i].to)) return 0;
    }
    return 1;
}
// The first of those behind `next` that has to wait for it: all others that have to come after that one. NULL: there is no such one, or
// `next` itself has to wait.
static uint8_t *who_needs(Graph *g, int next, const uint8_t *system) {
    uint32_t many = 0;
    for (uint32_t i = 0; i < g->n; i++) {
        const uint8_t *other = ptr(g->node[i], SYSTEM);
        g->needs[i] = g->behind[i] && other && at64(other, RUN) - g_moved != INTERFACE && (other[ANYTHING] || shares(other, system));
        many += g->needs[i];
    }
    if (g->needs[next] || !many) return NULL;
    int one = -1;
    for (uint32_t i = 0; i < g->n; i++) { // cross out all that come after another of them
        if (!g->needs[i] || !reach(g, (int)i, g->after)) continue;
        for (uint32_t k = 0; k < g->n; k++) if (k != i && g->after[k]) g->needs[k] = 0;
    }
    for (uint32_t i = 0; i < g->n; i++) if (g->needs[i]) one = one < 0 ? (int)i : (int)g->n;
    return one < 0 || one == (int)g->n ? NULL : (uint8_t *)(uintptr_t)g->node[one];
}
// NULL: found, or this isn't the client's level (then without links). Else why not.
static const char *find(const uint8_t *world, Found *f, Graph *g) { // g: empty
    const uint8_t *first = ptr(world, 0x68);
    const Found was = *f;
    f->n = 0, f->left[0] = f->left[1] = NULL;
    if (!first) return NULL;
    if (place_of(g, first, 1) < 0 || !reach(g, 0, g->behind)) return "there are too many systems";
    if (was.world == world && was.n && still_there(g, &was)) order(&was, 1);
    int at[FREE], interface = -1, next = -1;
    for (int k = 0; k < FREE; k++) at[k] = -1;
    for (uint32_t i = 0; i < g->n; i++) {
        const uint8_t *system = ptr(g->node[i], SYSTEM);
        const uint64_t run = system ? at64(system, RUN) - g_moved : 0;
        for (int k = 0; k < FREE; k++) if (run == lets_go[k]) at[k] = (int)i;
        if (run == INTERFACE) interface = (int)i;
    }
    if (at[CLOTH] < 0) return NULL; // the server's
    if (at[STORE] < 0 || interface < 0) return "one of the systems is missing";
    // The next for GameThread only is the one that all of them let go
    for (int k = CLOTH; k <= STORE; k++) {
        const uint8_t *const *are;
        const uint32_t n = after(g->node[at[k]], &are);
        for (uint32_t i = 0; i < n; i++) {
            const uint8_t *system = ptr(are[i], SYSTEM);
            if (!system || system[ANY_THREAD]) continue;
            const int here = place_of(g, are[i], 0);
            if (next >= 0 && next != here) return "the systems at the clothes are linked in another way";
            next = here;
        }
    }
    if (next < 0 || next == interface) return "another system comes after the clothes";
    if (!reach(g, next, g->behind)) return "there are too many systems";
    if (!g->behind[interface]) return "the systems come in another order";
    Found to = {.world = world, .next = (uint8_t *)(uintptr_t)g->node[next]};
    for (int k = 0; k < (g_how > 1 ? FREE : STORE + 1); k++) {
        if (at[k] < 0) continue;
        if (g->behind[at[k]]) return "the systems come in another order";
        uint8_t *needs = who_needs(g, next, ptr(g->node[at[k]], SYSTEM));
        if (!needs) {
            if (k <= STORE) return "another system needs the clothes before the lights do";
            continue;
        }
        const uint8_t *const *are;
        const uint32_t n = after(g->node[at[k]], &are);
        for (uint32_t i = 0; i < n; i++) {
            if (are[i] != to.next) continue;
            if (to.n == LINKS) return "there are too many links";
            to.link[to.n++] = (Link){(const uint8_t **)(uintptr_t)(are + i), (uint8_t *)(uintptr_t)g->node[at[k]], needs};
        }
    }
    if (at32(to.next, WAITS_FOR) <= to.n) return "nothing else would start the next one";
    to.left[0] = (const uint32_t *)(const void *)(g->node[at[CLOTH]] + LEFT);
    if (g_how > 1 && at[MUFFLED] >= 0) to.left[1] = (const uint32_t *)(const void *)(g->node[at[MUFFLED]] + LEFT);
    *f = to;
    return NULL;
}
__attribute__((used)) void bg3_beside_update(const uint8_t *world) { // on the thread that updates this level, before the first system
    static __thread Found f;
    const uint32_t made = __atomic_load_n(&bg3_beside_made, __ATOMIC_ACQUIRE);
    if (f.world != world || f.made != made) {
        static int told;
        Graph *g = calloc(1, sizeof *g);
        const char *why = g ? find(world, &f, g) : "no memory";
        free(g);
        if (why) f.n = 0, fprintf(stderr, "[beside] the game's order stays: %s\n", why);
        else if (f.n && !told) told = 1, fprintf(stderr, "[beside] GameThread no longer waits for clothes and hair before it works out the interface; %u links changed\n", f.n);
        f.world = world, f.made = made;
    }
    if (!f.n) {
        if (bg3_beside_hold.world == world) bg3_beside_hold.world = NULL; // a level that's gone was in the same place
        return;
    }
    const int own = bg3_ab_off("beside");
    int rest = rests(f.next);
    for (uint32_t i = 0; i < f.n; i++) rest = rest && rests(f.link[i].to);
    if (rest) order(&f, own);
    bg3_beside_hold.left[0] = own ? NULL : f.left[0], bg3_beside_hold.left[1] = own ? NULL : f.left[1], bg3_beside_hold.world = world; // only this thread looks at the numbers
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
        ADDR("x16", "bg3_beside_on") "ldr x16, [x16, #8]\n br x16\n"
        // where the update begins to help; x3: the level, x0, x27 and x28 are set next
        ".globl " SYM("bg3_beside_help_hook") "\n" SYM("bg3_beside_help_hook") ":\n"
        ADDR("x16", "bg3_beside_hold") "ldr x17, [x16]\n cmp x17, x3\n b.ne 2f\n"
        "ldr x17, [x16, #8]\n cbz x17, 1f\n ldar w17, [x17]\n cbz w17, 3f\n"
        "1: ldr x17, [x16, #16]\n cbz x17, 2f\n ldar w17, [x17]\n cbz w17, 3f\n"
        "2: add x28, x3, #0x158\n ldar x0, [x28]\n" ADDR("x16", "bg3_beside_on") "ldr x16, [x16, #16]\n br x16\n"
        "3: yield\n" ADDR("x16", "bg3_beside_on") "ldr x16, [x16, #24]\n br x16\n");

static void jump(uint8_t *from, const char *to) {
    const uint32_t code[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t at = (uint64_t)(uintptr_t)to;
    memcpy(from, code, 8), memcpy(from + 8, &at, 8);
}
int bg3_cloth_beside_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at, uint64_t moved) {
    const char *e = getenv("BG3_CLOTH_BESIDE");
    if (!e || atoi(e) < 1) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t update = 0, build = 0;
    int found = 0;
    for (uint32_t i = 0; i < fns; i++) {
        if (f[i].va == UPDATE) update = f[i].off, found |= 1;
        if (f[i].va == BUILD) build = f[i].off, found |= 2;
    }
    if (found != 3 || update + NO_HELP + 8 > code_size || build + 16 > code_size || memcmp(code + update + AT, update_code, 16) || memcmp(code + build, build_code, 16) ||
        memcmp(code + update + AT_HELP, help_code, 16) || memcmp(code + update + NO_HELP, no_help_code, 8)) {
        fprintf(stderr, "[beside] the update isn't what was expected; its order stays as it was\n");
        return 0;
    }
    g_moved = moved, g_how = atoi(e);
    bg3_beside_on[0] = runs_at + update + AT + 16, bg3_beside_on[1] = runs_at + build + 16, bg3_beside_on[2] = runs_at + update + AT_HELP + 16, bg3_beside_on[3] = runs_at + update + NO_HELP;
    jump(code + update + AT, bg3_beside_update_hook), jump(code + build, bg3_beside_build_hook), jump(code + update + AT_HELP, bg3_beside_help_hook);
    return 1;
}
