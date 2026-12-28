// BG3_SYSTEMS=1: what the part of a frame waits for that GameThread works out itself, before it signals the drawing (turns.c).
//
// Most of that part is the update of the level's entities: a graph of systems, each of which starts when those before it are
// done. Some may run on any thread, the others only on the one that updates the level, which takes them out of a ring of its own
// and helps with other jobs when that is empty. This takes the time of all systems and logs every 300 frames of the world, in ms
// per frame:
//
//   the parts        of GameThread's part, and of the update: until the last system has ended, what follows, and the changes
//                    that the systems have noted down and that are made at the end
//   GameThread       what it does until the last system has ended: systems of its ring, others, those of the game's server,
//                    other jobs, nothing
//   the limits       all systems together, those only for GameThread together, and the longest way if no system ever had to wait
//                    for a thread. The update can't be shorter than the last two. The game links the systems so (143b55820): in
//                    the order of their priorities, one that only GameThread may run comes after all before it, and all behind it
//                    come after it; between two such ones only those are linked that use the same components. So there is one more
//                    number: the longest way if only the latter counted, for all systems, and those that the game names itself. That
//                    is what more threads could give at best; a system may well use things that it doesn't declare
//   the longest way  back from the last system to end, always to the one before it that ended last. All its pieces together are
//                    the whole time until the last system has ended, so this says what to shorten: in how many of the frames a
//                    system was on it, how long it worked, and how long it was ready before a thread took it
//   the systems      with the most work, and those that waited longest for a thread
//   the order        every 3000 frames, for tools that try out other orders: all systems as they begin on average, when they begin and end, their work,
//                    G: only GameThread, A: may use anything, the places in this list of those before it that use the same components, and
//                    how often GameThread ran it
//
// With BG3_SYSTEMS_SLOW=<ms> also a line for each frame whose update takes longer, at most 40 per report: its parts and the largest pieces of its own longest way.
// The averages hide such frames. BG3_PROFILE_LONG=<ms>:<function>,... tells the profiler which systems' long times to look at (profile.c).
//
// "Waits": time in a system that went into the game's function that waits for a group of jobs and helps meanwhile. Systems that
// ran in it as well don't count, other jobs do.
//
// A system is named by the address of its function. With BG3_SYSTEMS_NAMES=<file> from tools/system_names.py by its name, and then
// all names are logged once, so that the tool can put them into a log of the console.
//
// All checks are around whole functions, but one around a call. The game has the function that runs a system also in the middle of
// two others; there a branch is changed, so that they call it. Not together with BG3_TURNS, which has a check at one of these places.
#include "profile.h"
#include "systems.h"
#include "../../platform/os/os.h"
#include "../../platform/os/waits.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, PLACES = 10, BRANCHES = 2 };
enum { SYSTEM, UPDATE, CHANGES, STEP, MAIN, AFTER, BEFORE, PHYSICS, WAITS, JOB };
#define SAVES {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */, \
               0xa9bf388d /* stp x13, x14, [x4, #-16]! */, 0xa9bf3083 /* stp x3, x12, [x4, #-16]! */}
static const struct { uint64_t fn; uint32_t at, is[4]; } place[PLACES] = {
    [SYSTEM] = {0x142af88a0, 0, SAVES},  // (rdi: the node)
    [UPDATE] = {0x142d1e1b0, 0, SAVES},  // (rdi: the level)
    [CHANGES] = {0x142486e10, 0, {0xa9bf7bfd, 0xf81f8c85 /* str x5, [x4, #-8]! */, 0xaa0403e5 /* mov x5, x4 */, 0xa9bf3c8e /* stp x14, x15, [x4, #-16]! */}}, // (rdi: the level)
    [STEP] = {0x142d1b9e0, 0, SAVES},
    [MAIN] = {0x142d1b990, 0, {0xa9bf7bfd, 0xf81f8c80 /* str x0, [x4, #-8]! */, 0x5800071c /* ldr x28, #0xe8 */, 0xf9400387 /* ldr x7, [x28] */}},
    [AFTER] = {0x142d1ecd0, 0, SAVES},
    [BEFORE] = {0x142d20350, 0, SAVES},
    [PHYSICS] = {0x1475ce2d0, 0, SAVES},
    [WAITS] = {0x142492000, 0, {0xa9bf7bfd, 0x910010fc /* add x28, x7, #4 */, 0x5300079b /* ubfx w27, w28, #0, #2 */, 0x3500affb /* cbnz w27, #0x1608 */}}, // (rdi: the group)
    [JOB] = {0x142d1e1b0, 0x13d4, {0xf81f8c97 /* str x23, [x4, #-8]! */, 0xb94002d0 /* ldr w16, [x22] */, 0x8b100290 /* add x16, x20, x16 */, 0xd63f0200 /* blr x16 */}},
};
enum { LITERAL = 0xe8, UNEVEN = 0x1608 }; // in MAIN: where the address is that it loads; in WAITS: where its branch goes
static const struct { uint64_t fn; uint32_t at, to, is[3]; } branch[BRANCHES] = { // "if the job isn't a system", the third of these
    {0x142d1e1b0, 0x620, 0x13cc, {0xf9001481 /* str x1, [x4, #0x28] */, 0xeb0c001f /* cmp x0, x12 */, 0x54006d21 /* b.ne */}},
    {0x14249aba0, 0x398, 0x8a0, {0xf9001089 /* str x9, [x4, #32] */, 0xeb01001f /* cmp x0, x1 */, 0x54002801 /* b.ne */}},
};

uint64_t bg3_systems_on[PLACES + 2]; // where to go on after each place, where the branch in WAITS goes, and what MAIN loads
extern char bg3_systems_hooks[];
extern uint64_t g_bg3_moved;
extern volatile uint64_t bg3_played_from;

#ifdef __APPLE__
#define SYM(s) "_" s
#define LOAD(r, n) "adrp x16, _bg3_systems_on@PAGE\n add x16, x16, _bg3_systems_on@PAGEOFF\n ldr " r ", [x16, #8*" n "]\n"
#else
#define SYM(s) s
#define LOAD(r, n) "adrp x16, bg3_systems_on\n add x16, x16, :lo12:bg3_systems_on\n ldr " r ", [x16, #8*" n "]\n"
#endif
// The game's registers are in x0 to x15 and v0 to v15, of which a C function may change most; so all are kept, and x16 and x17,
// which say how a function returned. x20 to x28 stay as they are over a call.
#define KEEP                                                                                                                       \
    "sub sp, sp, #672\n"                                                                                                           \
    "stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n stp x8, x9, [sp, #64]\n"           \
    "stp x10, x11, [sp, #80]\n stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n stp x16, x17, [sp, #128]\n"                    \
    "stp q0, q1, [sp, #144]\n stp q2, q3, [sp, #176]\n stp q4, q5, [sp, #208]\n stp q6, q7, [sp, #240]\n"                          \
    "stp q8, q9, [sp, #272]\n stp q10, q11, [sp, #304]\n stp q12, q13, [sp, #336]\n stp q14, q15, [sp, #368]\n"                    \
    "stp q16, q17, [sp, #400]\n stp q18, q19, [sp, #432]\n stp q20, q21, [sp, #464]\n stp q22, q23, [sp, #496]\n"                  \
    "stp q24, q25, [sp, #528]\n stp q26, q27, [sp, #560]\n stp q28, q29, [sp, #592]\n stp q30, q31, [sp, #624]\n"
#define BRING_BACK                                                                                                                 \
    "ldp q0, q1, [sp, #144]\n ldp q2, q3, [sp, #176]\n ldp q4, q5, [sp, #208]\n ldp q6, q7, [sp, #240]\n"                          \
    "ldp q8, q9, [sp, #272]\n ldp q10, q11, [sp, #304]\n ldp q12, q13, [sp, #336]\n ldp q14, q15, [sp, #368]\n"                    \
    "ldp q16, q17, [sp, #400]\n ldp q18, q19, [sp, #432]\n ldp q20, q21, [sp, #464]\n ldp q22, q23, [sp, #496]\n"                  \
    "ldp q24, q25, [sp, #528]\n ldp q26, q27, [sp, #560]\n ldp q28, q29, [sp, #592]\n ldp q30, q31, [sp, #624]\n"                  \
    "ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n ldp x8, x9, [sp, #64]\n"           \
    "ldp x10, x11, [sp, #80]\n ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n ldp x16, x17, [sp, #128]\n"                    \
    "add sp, sp, #672\n"
#define BEGINS(n) KEEP "mov w0, #" n "\n mov x1, x7\n bl " SYM("bg3_systems_begins") "\n" BRING_BACK
#define ENDS(n) KEEP "mov w0, #" n "\n bl " SYM("bg3_systems_ends") "\n" BRING_BACK
// Around a whole function: it comes back to the second half.
#define AROUND(n, first)                                                                                                           \
    ".p2align 10\n stp x29, x30, [sp, #-16]!\n" BEGINS(n) "adr x30, 1f\n" first LOAD("x16", n) "br x16\n"                          \
    "1:\n" ENDS(n) "ldp x29, x30, [sp], #16\n ret\n"
#define SAVE "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n"
__asm__(".text\n.p2align 10\n.globl " SYM("bg3_systems_hooks") "\n" SYM("bg3_systems_hooks") ":\n" // a hook every KiB, in the order of the places
        AROUND("0", SAVE)
        AROUND("1", SAVE)
        AROUND("2", "stp x29, x30, [sp, #-16]!\n str x5, [x4, #-8]!\n mov x5, x4\n stp x14, x15, [x4, #-16]!\n")
        AROUND("3", SAVE)
        AROUND("4", "stp x29, x30, [sp, #-16]!\n str x0, [x4, #-8]!\n" LOAD("x28", "11") "ldr x7, [x28]\n")
        AROUND("5", SAVE)
        AROUND("6", SAVE)
        AROUND("7", SAVE)
        AROUND("8", "stp x29, x30, [sp, #-16]!\n add x28, x7, #4\n ubfx w27, w28, #0, #2\n cbnz w27, 2f\n") "2: " LOAD("x16", "10") "br x16\n"
        ".p2align 10\n" BEGINS("9") "str x23, [x4, #-8]!\n ldr w16, [x22]\n add x16, x20, x16\n blr x16\n" ENDS("9")
        "adrp x23, " 
#ifdef __APPLE__
        "_bg3_systems_on@PAGE\n add x23, x23, _bg3_systems_on@PAGEOFF\n"
#else
        "bg3_systems_on\n add x23, x23, :lo12:bg3_systems_on\n"
#endif
        "ldr x23, [x23, #8*9]\n br x23\n");

// ---- What the checks write down
enum { THREADS = 64, RING = 4096, DEPTH = 32, NODES = 1024, USES = 64, LINKS = 32768, EVERY = 300, MOST_WORK = 12, MOST_LATE = 5, MOST_ON_WAY = 30 };
typedef struct { const uint8_t *node; uint64_t begin, end; uint32_t inner, waits; uint64_t world; } Done; // inner: ns of systems done within it; waits: ns in WAITS, without these
typedef struct { int what; const void *of; uint64_t begin, inner, waits; } Open;
typedef struct { Done done[RING]; Open now[DEPTH]; uint32_t n, checks; int depth; } Thread;
typedef struct { uint64_t main, main_end, update, update_end, changes, step, before, after, physics, ring, others, server, jobs, world; } Frame; // from `changes` on: ns, but for the world
static Thread *g_threads;
static uint32_t g_count, g_ready;
static Frame g_frame, g_whole; // being measured, and the last that is over
static __thread Thread *t_me;
static __thread int t_asked, t_main; // t_main: in MAIN, so this is GameThread

// A copy of the client's graph, made by GameThread before an update, as the game may take the level away at any other time.
typedef struct { const uint8_t *node; uint64_t run; uint32_t index, first, links; int own, alone; } Node; // own: only for the thread of the level; alone: may use anything
typedef struct { uint64_t reads[USES], writes[USES]; } Uses; // a bit for each component; the numbers above 4095 begin again at 0
static struct { uint64_t world; uint32_t n, links, counted; } g_graph;
static Node *g_nodes;
static uint16_t *g_links, *g_places; // g_places: by hash, the place of a node + 1
static uint32_t g_again = 1; // copy it anew
static Uses *g_uses;
static uint64_t (*g_after)[NODES / 64]; // for each, those that have to be done before it, or after it if they come later
static int g_compared;

static uint64_t at64(const void *p, uint32_t at) { uint64_t v; memcpy(&v, (const uint8_t *)p + at, 8); return v; }
static uint32_t at32(const void *p, uint32_t at) { uint32_t v; memcpy(&v, (const uint8_t *)p + at, 4); return v; }
static int place_of(const uint8_t *node, int add) {
    for (uint32_t i = (uint32_t)(((uint64_t)(uintptr_t)node >> 4) * 0x9e3779b97f4a7c15u >> 40), k = 0; k < NODES * 2; k++) {
        uint16_t *p = &g_places[(i + k) % (NODES * 2)];
        if (*p && g_nodes[*p - 1].node == node) return *p - 1;
        if (*p) continue;
        if (!add || g_graph.n == NODES) return -1;
        g_nodes[g_graph.n].node = node, *p = (uint16_t)++g_graph.n;
        return (int)g_graph.n - 1;
    }
    return -1;
}
static uint32_t keys(const uint8_t *system, uint32_t set, const uint8_t **are) { // of one of the game's sets of numbers
    *are = (const uint8_t *)(uintptr_t)at64(system, set + 0x20);
    const uint32_t n = at32(system, set + 0x2c);
    return *are && n < 4096 ? n : 0;
}
enum { BEFORE_IT = 0x38, READS = 0x98, WRITES = 0xc8 }; // where a system has these sets
static void copy_uses(void) {
    const uint8_t *are;
    memset(g_uses, 0, g_graph.n * sizeof *g_uses), memset(g_after, 0, g_graph.n * sizeof *g_after), g_compared = 0;
    for (uint32_t i = 0; i < g_graph.n; i++) {
        const uint8_t *system = (const uint8_t *)(uintptr_t)at64(g_nodes[i].node, 0x20);
        if (!system) continue;
        for (uint32_t k = 0, n = keys(system, READS, &are); k < n; k++) { const uint32_t c = at32(are, k * 4) % (USES * 64); g_uses[i].reads[c / 64] |= 1ull << c % 64; }
        for (uint32_t k = 0, n = keys(system, WRITES, &are); k < n; k++) { const uint32_t c = at32(are, k * 4) % (USES * 64); g_uses[i].writes[c / 64] |= 1ull << c % 64; }
        for (uint32_t k = 0, n = keys(system, BEFORE_IT, &are); k < n; k++)
            for (uint32_t b = 0; b < g_graph.n; b++) if (g_nodes[b].index == at32(are, k * 4)) g_after[i][b / 64] |= 1ull << b % 64;
    }
}
static void compare_uses(void) { // once for each graph, on the thread that shows the frames
    for (uint32_t i = 0; i < g_graph.n; i++)
        for (uint32_t b = 0; b < i; b++) {
            uint64_t both = (uint64_t)(g_nodes[i].alone || g_nodes[b].alone);
            for (int w = 0; w < USES; w++) both |= (g_uses[i].writes[w] & (g_uses[b].reads[w] | g_uses[b].writes[w])) | (g_uses[i].reads[w] & g_uses[b].writes[w]);
            if (both) g_after[i][b / 64] |= 1ull << b % 64;
            if (both || g_after[i][b / 64] >> b % 64 & 1) g_after[b][i / 64] |= 1ull << i % 64;
            if (g_after[b][i / 64] >> i % 64 & 1) g_after[i][b / 64] |= 1ull << b % 64;
        }
    g_compared = 1;
}
static void copy_graph(const uint8_t *world) {
    memset(g_places, 0, NODES * 2 * sizeof *g_places), memset(&g_graph, 0, sizeof g_graph);
    const uint8_t *first = (const uint8_t *)(uintptr_t)at64(world, 0x68);
    if (!first) return;
    place_of(first, 1);
    for (uint32_t i = 0; i < g_graph.n; i++) {
        Node *n = &g_nodes[i];
        const uint8_t *const *after = (const uint8_t *const *)(uintptr_t)at64(n->node, 0x10), *system = (const uint8_t *)(uintptr_t)at64(n->node, 0x20);
        const uint32_t many = after ? at32(n->node, 0x1c) : 0;
        n->run = system ? at64(system, 0x18) : 0, n->index = system ? at32(system, 8) : 0, n->own = system && !system[0x11], n->alone = system && system[0x10];
        if (n->run) n->run -= g_bg3_moved;
        n->first = g_graph.links, n->links = 0;
        for (uint32_t k = 0; k < many && g_graph.links < LINKS; k++) {
            const int to = place_of(after[k], 1);
            if (to >= 0) g_links[g_graph.links++] = (uint16_t)to, n->links++;
        }
    }
    copy_uses();
    g_graph.world = (uint64_t)(uintptr_t)world, g_graph.counted = at32(world, 0x2cc);
}

static struct { uint64_t fn, ns; } g_long[4]; // BG3_PROFILE_LONG=<ms>:<function>,...
static uint32_t g_longs;
static void read_long(void) {
    g_longs = 0;
    for (const char *s = getenv("BG3_PROFILE_LONG"); s && *s && g_longs < 4;) {
        char *end;
        const double ms = strtod(s, &end);
        if (end == s || *end != ':' || !(ms > 0)) break;
        const uint64_t fn = strtoull(s = end + 1, &end, 16);
        if (end == s || (*end && *end != ',')) break;
        g_long[g_longs].fn = fn, g_long[g_longs++].ns = (uint64_t)(ms * 1e6);
        s = *end ? end + 1 : end;
    }
}
static void tell_waits(const void *node, int in) { // BG3_WAITS=in:<function>
    const uint8_t *system = (const uint8_t *)(uintptr_t)at64(node, 0x20);
    if (system) os_waits->system(at64(system, 0x18) - g_bg3_moved, in);
}
static Thread *self(void) {
    if (t_asked) return t_me;
    t_asked = 1;
    const uint32_t i = __atomic_fetch_add(&g_count, 1, __ATOMIC_ACQ_REL);
    return t_me = i < THREADS ? &g_threads[i] : NULL;
}
__attribute__((used)) void bg3_systems_begins(int what, const void *of) {
    Thread *t = self();
    if (!t) return;
    t->checks++;
    if (t->depth++ >= DEPTH) return;
    if (what == MAIN) t_main = 1, memset(&g_frame, 0, sizeof g_frame);
    if (what == UPDATE && t_main && !__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE) && (g_again || g_graph.world != (uint64_t)(uintptr_t)of)) copy_graph(of), g_again = 0;
    const uint64_t now = os_monotonic_ns();
    if (what == UPDATE && t_main) g_frame.update = now, g_frame.world = (uint64_t)(uintptr_t)of;
    t->now[t->depth - 1] = (Open){.what = what, .of = of, .begin = now};
    if (what == SYSTEM && waits()) tell_waits(of, 1);
}
__attribute__((used)) void bg3_systems_ends(int what) {
    Thread *t = self();
    if (!t || !t->depth || --t->depth >= DEPTH) return;
    const uint64_t now = os_monotonic_ns();
    const Open *o = &t->now[t->depth];
    const uint64_t ns = now - o->begin;
    Open *out = t->depth ? &t->now[t->depth - 1] : NULL;
    if (what == SYSTEM) {
        if (waits()) tell_waits(o->of, 0);
        const uint64_t world = at64(o->of, 0x28);
        for (uint32_t i = 0; i < g_longs; i++)
            if (ns > g_long[i].ns) {
                const uint8_t *system = (const uint8_t *)(uintptr_t)at64(o->of, 0x20);
                if (system && at64(system, 0x18) - g_bg3_moved == g_long[i].fn) bg3_profile_keep();
            }
        t->done[t->n % RING] = (Done){.node = o->of, .begin = o->begin, .end = now, .inner = (uint32_t)o->inner, .waits = (uint32_t)o->waits, .world = world};
        __atomic_store_n(&t->n, t->n + 1, __ATOMIC_RELEASE);
        if (t_main && g_frame.update && !g_frame.update_end) { // each without those within it
            const uint8_t *system = (const uint8_t *)(uintptr_t)at64(o->of, 0x20);
            *(world != g_frame.world ? &g_frame.server : system && !system[0x11] ? &g_frame.ring : &g_frame.others) += ns - o->inner;
        }
        if (out) out->inner += ns;
    } else if (out) out->inner += o->inner; // so that a system knows of those in a job or a wait within it
    if (what != SYSTEM && out) out->waits += what == WAITS ? ns - o->inner : o->waits; // of a wait within a wait only the outer one
    if (!t_main) return;
    switch (what) {
    case UPDATE: g_frame.update_end = now; break;
    case CHANGES: if (g_frame.update && !g_frame.update_end) g_frame.changes += ns; break;
    case STEP: g_frame.step += ns; break;
    case BEFORE: g_frame.before += ns; break;
    case AFTER: g_frame.after += ns; break;
    case PHYSICS: g_frame.physics += ns; break;
    case JOB: g_frame.jobs += ns - o->inner; break;
    case MAIN:
        t_main = 0, g_frame.main = o->begin, g_frame.main_end = now;
        if (g_frame.update_end && !__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) g_whole = g_frame, __atomic_store_n(&g_ready, 1, __ATOMIC_RELEASE);
        break;
    }
}

// ---- Making sense of it, on the thread that shows the frames
typedef struct { double work, waits, wait, way, way_work, begin, end; uint32_t times, on_way, mine; } Sum; // wait: from ready to begun; begin, end: from the update's beginning; way: work and wait on the longest way; mine: how often on GameThread
typedef struct { uint64_t begin, end, ready; double longest, work; uint32_t after, waits; int thread; } Run; // after: the one before it that ended last, + 1; longest: ms to its end if nobody waited
static Sum *g_sums;
static Run *g_runs;
static uint16_t *g_order;
static struct { double main, update, systems, rest, changes, step, before, after, physics, ring, others, server, jobs, nothing, work, own, longest, declared, foreign, looking; } g_all;
static double g_by[THREADS];
static uint32_t g_frames, g_declared, g_unknown, g_from, g_cut;
static char (*g_names)[64]; // by the number of the system's type, if there is a file with them
enum { NAMES = 8192 };

static double ms(uint64_t from, uint64_t to) { return to > from ? (double)(to - from) / 1e6 : 0; }
static int by_begin(const void *a, const void *b) {
    const uint64_t x = g_runs[*(const uint16_t *)a].begin, y = g_runs[*(const uint16_t *)b].begin;
    return x < y ? -1 : x > y;
}
static double declared(uint32_t ran) { // the longest way if only what they declare counted; g_order: as they began
    static double to[NODES];
    double longest = 0;
    if (!g_compared) compare_uses();
    for (uint32_t i = 0; i < ran; i++) {
        const uint32_t k = g_order[i];
        double from = 0;
        for (uint32_t b = 0; b < i; b++) if (to[b] > from && g_after[k][g_order[b] / 64] >> g_order[b] % 64 & 1) from = to[b];
        to[i] = from + g_runs[k].work, longest = to[i] > longest ? to[i] : longest;
    }
    return longest;
}
static const char *name(int k) {
    static char text[80];
    const Node *n = &g_nodes[k];
    if (g_names && n->index < NAMES && *g_names[n->index]) snprintf(text, sizeof text, "%s", g_names[n->index]);
    else snprintf(text, sizeof text, "%llx", (unsigned long long)n->run);
    return text;
}
enum { MOST = 5 };
typedef struct { int node, mine; double way, ready, waits; } Piece; // way: from when it was ready to when the next was; ready: how much of that no thread had taken it
static double g_slow; // BG3_SYSTEMS_SLOW
static uint32_t g_slow_told;
static Piece g_most[MOST]; // of the frame looked at, if it is slow
static void keep(Piece *most, Piece p) { // the largest first
    for (int i = 0; i < MOST; i++) if (p.way > most[i].way) { const Piece was = most[i]; most[i] = p, p = was; }
}
static void tell_slow(const Frame *f, uint64_t last, const Piece *most) {
    char text[600] = "";
    int n = 0;
    for (int i = 0; i < MOST && most[i].way > 0; i++)
        n += snprintf(text + n, sizeof text - (size_t)n, "; %s%s %.1f (ready for %.1f, waits %.1f)", name(most[i].node), most[i].mine ? " on GameThread" : "", most[i].way, most[i].ready, most[i].waits);
    g_slow_told++;
    fprintf(stderr, "[systems] slow: part %.1f, update %.1f, to the last system %.1f, changes %.1f; GameThread: its own %.1f, others %.1f, jobs %.1f%s\n", ms(f->main, f->main_end), ms(f->update, f->update_end),
            ms(f->update, last), f->changes / 1e6, f->ring / 1e6, f->others / 1e6, f->jobs / 1e6, text);
}
static void look(const Frame *f) {
    if (g_graph.world != f->world || !g_graph.n) return;
    memset(g_runs, 0, g_graph.n * sizeof *g_runs);
    const uint32_t threads = __atomic_load_n(&g_count, __ATOMIC_ACQUIRE);
    uint32_t ran = 0, unknown = 0;
    uint64_t last = 0;
    int at = -1;
    double by[THREADS] = {0}, foreign = 0;
    for (uint32_t t = 0; t < threads && t < THREADS; t++) {
        const uint32_t n = __atomic_load_n(&g_threads[t].n, __ATOMIC_ACQUIRE);
        for (uint32_t i = n; i && n - i < RING - 64; i--) { // the oldest may be written over meanwhile
            const Done d = g_threads[t].done[(i - 1) % RING];
            if (d.end <= f->update) break;
            if (d.begin >= f->update_end) continue;
            const double work = ms(d.begin, d.end) - d.inner / 1e6;
            if (d.world != f->world) { foreign += work; continue; }
            const int k = place_of(d.node, 0);
            if (k < 0) { unknown++; continue; }
            Run *r = &g_runs[k];
            if (r->end) continue;
            *r = (Run){.begin = d.begin, .end = d.end, .ready = f->update, .work = work, .waits = d.waits, .thread = (int)t};
            g_order[ran++] = (uint16_t)k, by[t] += work;
            if (d.end > last) last = d.end, at = k;
        }
    }
    if (unknown || ran + 1 < g_graph.n) g_again = 1; // the game has made its graph anew, or some haven't been written down
    if (unknown || at < 0) { g_unknown++; return; }
    if (ran < g_graph.n) g_cut++;
    qsort(g_order, ran, sizeof *g_order, by_begin);
    double longest = 0, work = 0, own = 0;
    int mine = -1;
    for (uint32_t i = 0; i < ran && mine < 0; i++) if (g_nodes[g_order[i]].own) mine = g_runs[g_order[i]].thread;
    for (uint32_t i = 0; i < ran; i++) { // in this order each comes after those before it in the graph
        const uint32_t k = g_order[i];
        Run *r = &g_runs[k];
        Sum *s = &g_sums[k];
        if (r->ready > r->begin) r->ready = r->begin; // the one before it is only done when it has started the others
        r->longest += r->work, longest = r->longest > longest ? r->longest : longest;
        work += r->work, own += g_nodes[k].own ? r->work : 0;
        s->times++, s->mine += r->thread == mine, s->work += r->work, s->waits += r->waits / 1e6, s->wait += ms(r->ready, r->begin);
        s->begin += ms(f->update, r->begin), s->end += ms(f->update, r->end);
        for (uint32_t l = 0; l < g_nodes[k].links; l++) {
            Run *to = &g_runs[g_links[g_nodes[k].first + l]];
            if (!to->end) continue;
            if (r->longest > to->longest) to->longest = r->longest;
            if (r->end > to->ready) to->ready = r->end, to->after = k + 1;
        }
    }
    uint64_t until = last; // the pieces on the way: each to where the next was ready
    const int is_slow = g_slow > 0 && ms(f->update, f->update_end) > g_slow && g_slow_told < 40;
    if (is_slow) memset(g_most, 0, sizeof g_most);
    for (int guard = 0; at >= 0 && guard < NODES; guard++) {
        const Run *r = &g_runs[at];
        if (is_slow) keep(g_most, (Piece){.node = at, .way = ms(r->ready, until), .ready = ms(r->ready, r->begin), .waits = r->waits / 1e6, .mine = r->thread == mine});
        Sum *s = &g_sums[at];
        s->on_way++, s->way += ms(r->ready, until), s->way_work += ms(r->begin, until), until = r->ready;
        at = (int)r->after - 1;
    }
    if (is_slow) tell_slow(f, last, g_most);
    if (g_frames++ % 8 == 0) g_all.declared += declared(ran), g_declared++;
    g_all.main += ms(f->main, f->main_end), g_all.update += ms(f->update, f->update_end), g_all.systems += ms(f->update, last);
    g_all.rest += ms(last, f->update_end) - f->changes / 1e6, g_all.changes += f->changes / 1e6;
    g_all.step += f->step / 1e6, g_all.before += f->before / 1e6, g_all.after += f->after / 1e6, g_all.physics += f->physics / 1e6;
    const double busy = (f->ring + f->others + f->server + f->jobs) / 1e6;
    g_all.ring += f->ring / 1e6, g_all.others += f->others / 1e6, g_all.server += f->server / 1e6, g_all.jobs += f->jobs / 1e6;
    g_all.nothing += ms(f->update, last) > busy ? ms(f->update, last) - busy : 0;
    g_all.work += work, g_all.own += own, g_all.longest += longest, g_all.foreign += foreign;
    for (uint32_t t = 0; t < THREADS; t++) g_by[t] += by[t];
}
static double wait_of(const Sum *s) { return s->wait; }
static double work_of(const Sum *s) { return s->work; }
static double way_of(const Sum *s) { return s->way; }
static void list(const char *what, double (*by)(const Sum *), uint32_t most, uint8_t *told) { // told: these are in the log already
    const double n = g_frames;
    for (uint32_t i = 0; i < most; i++) {
        int k = -1;
        for (uint32_t c = 0; c < g_graph.n; c++) if (!told[c] && g_sums[c].times && by(&g_sums[c]) / n >= 0.02 && (k < 0 || by(&g_sums[c]) > by(&g_sums[k]))) k = (int)c;
        if (k < 0) break;
        const Sum *s = &g_sums[k];
        told[k] = 1;
        fprintf(stderr, "[systems] %s: %s%s%s %.3f; on the way in %.0f%%, worked %.3f of it; in all: worked %.3f (waits %.3f), ready for %.3f\n", what, name(k), g_nodes[k].own ? " (only GameThread)" : "", g_nodes[k].alone ? " (may use anything)" : "",
                by(s) / n, 100.0 * s->on_way / n, s->way_work / n, s->work / n, s->waits / n, s->wait / n);
    }
}
static void rest_of_way(const uint8_t *told) { // there are hundreds of small ones
    double way = 0, work = 0, times = 0;
    for (uint32_t i = 0; i < g_graph.n; i++) if (!told[i]) way += g_sums[i].way, work += g_sums[i].way_work, times += g_sums[i].on_way;
    fprintf(stderr, "[systems] the longest way: the other %.0f systems on it %.3f, worked %.3f of it\n", times / g_frames, way / g_frames, work / g_frames);
}
static void read_names(void) { // the address of the number of each type, and its name
    const char *path = getenv("BG3_SYSTEMS_NAMES");
    FILE *f = path && *path ? fopen(path, "r") : NULL;
    if (!f) return;
    char line[300], of[256];
    unsigned long long at;
    if ((g_names = calloc(NAMES, sizeof *g_names)))
        while (fgets(line, sizeof line, f)) {
            if (sscanf(line, "%llx %255s", &at, of) != 2) continue;
            const uint32_t index = *(const volatile uint32_t *)(uintptr_t)(at + g_bg3_moved);
            if (index < NAMES) snprintf(g_names[index], sizeof *g_names, "%.63s", of);
        }
    fclose(f);
    for (uint32_t i = 0; g_names && i < g_graph.n; i++)
        if (g_nodes[i].index < NAMES && *g_names[g_nodes[i].index] && g_nodes[i].run) fprintf(stderr, "[systems] name %llx %s\n", (unsigned long long)g_nodes[i].run, g_names[g_nodes[i].index]);
}
static int by_mean(const void *a, const void *b) {
    const Sum *x = &g_sums[*(const uint16_t *)a], *y = &g_sums[*(const uint16_t *)b];
    const double p = x->begin / x->times, q = y->begin / y->times;
    return p < q ? -1 : p > q;
}
static void tell_order(void) {
    static uint16_t order[NODES];
    uint32_t n = 0;
    for (uint32_t i = 0; i < g_graph.n; i++) if (g_sums[i].times) order[n++] = (uint16_t)i;
    qsort(order, n, sizeof *order, by_mean);
    if (!g_compared) compare_uses();
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t k = order[i];
        const Sum *s = &g_sums[k];
        static char text[4000];
        int l = snprintf(text, sizeof text, "%u %s %s%s %.3f %.3f %.3f:", i, name((int)k), g_nodes[k].own ? "G" : "-", g_nodes[k].alone ? "A" : "-", s->begin / s->times, s->end / s->times, s->work / s->times);
        for (uint32_t b = 0; b < i && l < 3900; b++) if (g_after[k][order[b] / 64] >> order[b] % 64 & 1) l += snprintf(text + l, sizeof text - (size_t)l, " %u", b);
        fprintf(stderr, "[order] %s; on GameThread %.0f%%\n", text, 100.0 * s->mine / s->times);
    }
}
static void forget(void) {
    memset(g_sums, 0, NODES * sizeof *g_sums), memset(&g_all, 0, sizeof g_all), memset(g_by, 0, sizeof g_by), g_frames = g_declared = g_unknown = g_cut = g_slow_told = 0;
}
static uint32_t checks(void) {
    uint32_t n = 0;
    for (uint32_t t = 0; t < g_count && t < THREADS; t++) n += g_threads[t].checks;
    return n;
}
static void tell(uint32_t shown) {
    static int told;
    if (!told) told = 1, read_names();
    const double n = g_frames;
    const uint32_t sum = checks();
    uint32_t own = 0, alone = 0;
    for (uint32_t i = 0; i < g_graph.n; i++) own += (uint32_t)g_nodes[i].own, alone += (uint32_t)g_nodes[i].alone;
    fprintf(stderr, "[systems] %u frames, ms: GameThread's part %.2f, of it the step %.2f: before the update %.2f, the update %.2f, after it %.2f, physics %.2f, the rest %.2f\n", g_frames, g_all.main / n,
            g_all.step / n, g_all.before / n, g_all.update / n, g_all.after / n, g_all.physics / n, (g_all.step - g_all.before - g_all.update - g_all.after - g_all.physics) / n);
    fprintf(stderr, "[systems] the update: %.2f until the last system has ended, then %.2f until all jobs are done, %.2f for the changes\n", g_all.systems / n, g_all.rest / n, g_all.changes / n);
    fprintf(stderr, "[systems] GameThread until then: systems only it may run %.2f, other systems %.2f, the server's %.2f, other jobs %.2f, nothing %.2f\n", g_all.ring / n, g_all.others / n,
            g_all.server / n, g_all.jobs / n, g_all.nothing / n);
    fprintf(stderr, "[systems] the limits: %u systems (the game counts %u, %u only for GameThread, %u links) work %.2f in all, those only for GameThread %.2f, the longest way without waiting %.2f, and by what they declare %.2f (%u may use anything); the server's meanwhile %.2f\n",
            g_graph.n, g_graph.counted, own, g_graph.links, g_all.work / n, g_all.own / n, g_all.longest / n, g_all.declared / (g_declared ? g_declared : 1), alone, g_all.foreign / n);
    char text[900];
    int l = snprintf(text, sizeof text, "[systems] work by thread:");
    for (int t = 0; t < THREADS && l < 800; t++) if (g_by[t] / n >= 0.01) l += snprintf(text + l, sizeof text - (size_t)l, " %.2f", g_by[t] / n);
    fprintf(stderr, "%s; %.0f checks per frame, %.2f ms to look through them%s\n", text, (double)(sum - g_from) / shown, g_all.looking / n, g_cut ? "; some systems weren't seen" : "");
    if (g_unknown) fprintf(stderr, "[systems] %u frames left out, as the game had made its graph anew\n", g_unknown);
    uint8_t *told_of = calloc(g_graph.n, 1);
    if (told_of) list("the longest way", way_of, MOST_ON_WAY, told_of), rest_of_way(told_of), list("most work of the others", work_of, MOST_WORK, told_of), list("waited for a thread of the others", wait_of, MOST_LATE, told_of);
    free(told_of);
    static int tells;
    if (tells++ % 10 == 1) tell_order();
    forget(), g_from = sum;
}
void bg3_systems_frame(void) {
    if (!g_threads) return;
    static uint32_t shown;
    shown++;
    if (!__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) return;
    if (!bg3_played_from) shown = 0, g_from = checks(); // the world is also drawn behind the loading screen
    else {
        const uint64_t since = os_monotonic_ns();
        static uint64_t world;
        if (world != g_whole.world) world = g_whole.world, forget();
        look(&g_whole);
        g_all.looking += ms(since, os_monotonic_ns());
        if (shown >= EVERY && g_frames) tell(shown), shown = 0;
    }
    __atomic_store_n(&g_ready, 0, __ATOMIC_RELEASE);
}

int bg3_systems_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_SYSTEMS"), *turns = getenv("BG3_TURNS");
    if (!e || !*e || !strcmp(e, "0")) return 0;
    if (turns && *turns && strcmp(turns, "0")) {
        fprintf(stderr, "[systems] doesn't go with BG3_TURNS; nothing is measured\n");
        return 0;
    }
    const char *slow = getenv("BG3_SYSTEMS_SLOW");
    g_slow = slow ? atof(slow) : 0, read_long();
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t at[PLACES], from[BRANCHES];
    uint32_t found = 0;
    for (uint32_t i = 0; i < fns; i++) {
        for (int k = 0; k < PLACES; k++) if (f[i].va == place[k].fn) at[k] = (uint64_t)f[i].off + place[k].at, found |= 1u << k;
        for (int k = 0; k < BRANCHES; k++) if (f[i].va == branch[k].fn) from[k] = (uint64_t)f[i].off + branch[k].at, found |= 1u << (PLACES + k);
    }
    int fits = found == (1u << (PLACES + BRANCHES)) - 1;
    for (int k = 0; fits && k < PLACES; k++) fits = at[k] + 16 <= code_size && !memcmp(code + at[k], place[k].is, 16);
    for (int k = 0; fits && k < BRANCHES; k++) fits = from[k] + 12 <= code_size && !memcmp(code + from[k], branch[k].is, 12);
    fits = fits && at[MAIN] + LITERAL + 8 <= code_size;
    if (fits) {
        g_nodes = calloc(NODES, sizeof *g_nodes), g_links = calloc(LINKS, sizeof *g_links), g_places = calloc(NODES * 2, sizeof *g_places);
        g_sums = calloc(NODES, sizeof *g_sums), g_runs = calloc(NODES, sizeof *g_runs), g_order = calloc(NODES, sizeof *g_order);
        g_uses = calloc(NODES, sizeof *g_uses), g_after = calloc(NODES, sizeof *g_after), g_threads = calloc(THREADS, sizeof *g_threads);
    }
    if (!fits || !g_nodes || !g_links || !g_places || !g_sums || !g_runs || !g_order || !g_uses || !g_after || !g_threads) {
        fprintf(stderr, "[systems] %s; nothing is measured\n", fits ? "no memory" : "the game's code isn't what was expected");
        g_threads = NULL;
        return 0;
    }
    memcpy(&bg3_systems_on[PLACES + 1], code + at[MAIN] + LITERAL, 8);
    for (int k = 0; k < PLACES; k++) {
        const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
        const uint64_t to = (uint64_t)(uintptr_t)(bg3_systems_hooks + 1024 * k);
        memcpy(code + at[k], jump, 8), memcpy(code + at[k] + 8, &to, 8);
        bg3_systems_on[k] = runs_at + at[k] + 16;
    }
    bg3_systems_on[PLACES] = runs_at + at[WAITS] + UNEVEN;
    for (int k = 0; k < BRANCHES; k++) {
        const uint32_t always = 0x14000000 /* b */ | ((branch[k].to - branch[k].at - 8) / 4);
        memcpy(code + from[k] + 8, &always, 4);
    }
    fprintf(stderr, "[systems] measures what GameThread's part of a frame waits for\n");
    return 1;
}
