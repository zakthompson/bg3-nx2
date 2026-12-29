// The physics of bodies with joints: the dead and the thrown, but also what hangs from the living. The face of a mind flayer has four chains of 11 parts,
// a tiefling's tail is one of 8. Resting bodies are put to sleep by PhysX and cost nothing; those of the living never rest.
//
//   BG3_JOINT_ROUNDS=<n>  the solver goes over the contacts and joints of an island at most n times per step. The game asks for 10 to 20, PhysX's own
//                         default is 4. Fewer leave joints a little softer. BG3_AB=joints:<s> compares. Only where one thread solves an island, which
//                         is nearly always.
//   BG3_JOINT_WORK=<n>  a limit for large islands only: groups of contacts times rounds is at most n, but no island gets fewer than 4 rounds because of
//                         it. In the battle at the helm of the Nautiloid the game asks for 64 rounds for the fallen, and up to 17 of them touch, with 290
//                         groups: 50 to 80 ms per frame until they rest (log 444). An ordinary island has 10 rounds and under 100 groups.
//   BG3_AWAKE_LOG=<s>  every so many seconds, for each that is awake: its parts, the steps it has been awake without a break, threshold and time left, how far it
//                    has moved since the last report; and what the solver was given: islands, bodies, contacts, iterations,
//                    the largest island (by contacts times rounds).
//
// Read in physx::Sc::ArticulationSim::sleepCheck (14574c490), which is called once per step for each that is awake, and at the start of
// physx::Dy::SolverCoreGeneral::solveV_Blocks (145718e80), once per island that one thread solves.
#include "joints.h"
#include "keep.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, MOST = 256, HIST = 65, LEAST = 4 /* PhysX's own default */ };
static const uint64_t CHECK = 0x14574c490 /* (rdi: the body, xmm0: the step's length) */, SOLVE = 0x145718e80 /* (rsi: what is to be solved) */;
static const uint32_t check_is[4] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xb94030f6 /* ldr w22, [x7, #48] */, 0x710002df /* cmp w22, #0 */, 0x54000fa0 /* b.eq +0x1f4 */},
                      solve_is[4] = {0xa9bf7bfd, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */, 0xa9bf388d /* stp x13, x14 */, 0xa9bf3083 /* stp x3, x12 */};
uint64_t bg3_joints_check_on, bg3_joints_check_out, bg3_joints_solve_on;
extern char bg3_joints_check_hook[], bg3_joints_solve_hook[];
static int g_log;
static uint32_t g_most, g_work, g_as_game; // rounds; groups times rounds; 0: no limit. g_as_game: a turn without either

__asm__(".text\n.p2align 4\n.globl " SYM("bg3_joints_check_hook") "\n" SYM("bg3_joints_check_hook") ":\n"
        KEEP "mov x0, x7\n bl " SYM("bg3_joints_check") "\n" BRING_BACK
        "stp x29, x30, [sp, #-16]!\n ldr w22, [x7, #48]\n cmp w22, #0\n b.eq 1f\n" LOAD("x16", "bg3_joints_check_on") "br x16\n"
        "1: " LOAD("x16", "bg3_joints_check_out") "br x16\n"
        ".p2align 4\n.globl " SYM("bg3_joints_solve_hook") "\n" SYM("bg3_joints_solve_hook") ":\n"
        KEEP "mov x0, x6\n bl " SYM("bg3_joints_solve") "\n" BRING_BACK
        "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n" LOAD("x16", "bg3_joints_solve_on") "br x16\n");

typedef struct { uint64_t body; uint32_t steps, last, parts; float threshold, left, at[3], told[3]; int known; } Body;
static Body g_body[MOST];
static uint32_t g_step, g_full; // counted by the first body of a step: the same one again means a new step
static uint32_t g_islands, g_jointed, g_groups, g_iterations[HIST], g_frames;
static uint32_t g_lock, g_largest[3]; // contacts, bodies, rounds

static uint64_t at64(uint64_t p) { uint64_t v; memcpy(&v, (const void *)(uintptr_t)p, 8); return v; }
static uint32_t at32(uint64_t p) { uint32_t v; memcpy(&v, (const void *)(uintptr_t)p, 4); return v; }
static float atf(uint64_t p) { float v; memcpy(&v, (const void *)(uintptr_t)p, 4); return v; }
static void lock(void) { while (__atomic_exchange_n(&g_lock, 1, __ATOMIC_ACQUIRE)) os_pause(); }
static void unlock(void) { __atomic_store_n(&g_lock, 0, __ATOMIC_RELEASE); }

__attribute__((used)) void bg3_joints_check(uint64_t body) {
    const uint64_t parts = at64(body + 0x28), core = at64(body + 0x10);
    if (!at32(body + 0x30) || !parts || !core) return;
    lock();
    Body *b = NULL, *old = &g_body[0];
    for (int i = 0; i < MOST && !b; i++) {
        if (g_body[i].body == body) b = &g_body[i];
        else if (old->body && (!g_body[i].body || g_step - g_body[i].last > g_step - old->last)) old = &g_body[i];
    }
    if (!b) { g_full += old->body && g_step - old->last < 2; memset(old, 0, sizeof *old), b = old, b->body = body, b->last = g_step; }
    if (b->last == g_step && b->steps) g_step++;
    if (g_step - b->last > 1) b->steps = 0, b->known = 0; // it slept
    b->steps++, b->last = g_step, b->parts = at32(body + 0x30), b->threshold = atf(core + 0x1c), b->left = atf(core + 0x24);
    const uint64_t first = at64(at64(parts) + 0x50); // the first part's own data: its turn, then its place
    for (int i = 0; i < 3 && first; i++) b->at[i] = atf(first + 0x20 + 4 * (uint64_t)i);
    unlock();
}
__attribute__((used)) void bg3_joints_solve(uint64_t what) {
    const uint32_t n = at32(what), groups = at32(what + 0x40), jointed = at32(what + 0x28);
    if (!__atomic_load_n(&g_as_game, __ATOMIC_RELAXED)) {
        uint32_t most = g_most ? g_most : n;
        if (g_work && groups && most > g_work / groups) most = g_work / groups > LEAST ? g_work / groups : most < LEAST ? most : LEAST;
        if (n > most) memcpy((void *)(uintptr_t)what, &most, 4);
    }
    if (!g_log) return;
    __atomic_fetch_add(&g_iterations[n < HIST ? n : HIST - 1], 1, __ATOMIC_RELAXED), __atomic_fetch_add(&g_islands, 1, __ATOMIC_RELAXED);
    if (groups * n > g_largest[0] * g_largest[2]) g_largest[0] = groups, g_largest[1] = jointed, g_largest[2] = n; // two threads at once: one of them
    __atomic_fetch_add(&g_jointed, jointed, __ATOMIC_RELAXED), __atomic_fetch_add(&g_groups, groups, __ATOMIC_RELAXED);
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
int bg3_joints_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_AWAKE_LOG"), *r = getenv("BG3_JOINT_ROUNDS"), *w = getenv("BG3_JOINT_WORK");
    const int log = e ? atoi(e) : 0, most = r ? atoi(r) : 0, work = w ? atoi(w) : 0;
    if (log <= 0 && most <= 0 && work <= 0) return 0;
    const Fn *c = find(meta, fns, CHECK), *s = find(meta, fns, SOLVE);
    if (!c || !s || (uint64_t)c->off + 16 > code_size || (uint64_t)s->off + 16 > code_size || memcmp(code + c->off, check_is, 16) || memcmp(code + s->off, solve_is, 16)) {
        fprintf(stderr, "[joints] the solver isn't what was expected; it stays as it was\n");
        return 0;
    }
    bg3_joints_check_on = runs_at + c->off + 16, bg3_joints_check_out = runs_at + c->off + 0x200, bg3_joints_solve_on = runs_at + s->off + 16;
    if (log > 0) put(code + c->off, bg3_joints_check_hook);
    put(code + s->off, bg3_joints_solve_hook);
    g_log = log > 0 ? log : 0, g_most = most > 0 ? (uint32_t)most : 0, g_work = work > 0 ? (uint32_t)work : 0;
    if (g_most || g_work) fprintf(stderr, "[joints] at most %u rounds, %u groups times rounds per island (0: no limit)\n", g_most, g_work);
    return 1;
}
void bg3_joints_frame(void) {
    static uint64_t next;
    if (g_most || g_work) __atomic_store_n(&g_as_game, (uint32_t)bg3_ab_off("joints"), __ATOMIC_RELAXED);
    if (!g_log) return;
    g_frames++;
    const uint64_t now = os_monotonic_ns();
    if (now < next) return;
    next = now + (uint64_t)g_log * 1000000000ull;
    static Body b[MOST];
    lock();
    memcpy(b, g_body, sizeof b);
    const uint32_t step = g_step;
    for (int i = 0; i < MOST; i++) memcpy(g_body[i].told, g_body[i].at, sizeof g_body[i].at), g_body[i].known = 1;
    unlock();
    int n = 0;
    for (int i = 0; i < MOST; i++) n += b[i].body && step - b[i].last < 2;
    fprintf(stderr, "[awake] %.1f s: %d with joints awake, %u frames; per frame: %.2f islands with %.1f of them and %.0f groups of contacts; iterations:", (double)now / 1e9, n, g_frames, (double)g_islands / g_frames,
            (double)g_jointed / g_frames, (double)g_groups / g_frames);
    for (int i = 0; i < HIST; i++) if (g_iterations[i]) fprintf(stderr, " %d: %ux", i, g_iterations[i]);
    fprintf(stderr, "; largest: %u groups, %u with joints, %u rounds%s\n", g_largest[0], g_largest[1], g_largest[2], g_full ? "; more than fit" : "");
    memset(g_largest, 0, sizeof g_largest);
    for (int i = 0; i < MOST; i++) {
        if (!b[i].body || step - b[i].last >= 2) continue;
        const float d[3] = {b[i].at[0] - b[i].told[0], b[i].at[1] - b[i].told[1], b[i].at[2] - b[i].told[2]};
        fprintf(stderr, "[awake]   %llx: %u parts, awake for %u steps, threshold %g, %.2f s left, at %.1f %.1f %.1f", (unsigned long long)b[i].body, b[i].parts, b[i].steps, (double)b[i].threshold,
                (double)b[i].left, (double)b[i].at[0], (double)b[i].at[1], (double)b[i].at[2]);
        if (b[i].known) fprintf(stderr, ", moved %.4f", (double)sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
        fprintf(stderr, "\n");
    }
    g_frames = g_islands = g_jointed = g_groups = 0, memset(g_iterations, 0, sizeof g_iterations);
}
