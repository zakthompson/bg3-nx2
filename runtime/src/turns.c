// BG3_TURNS=1: what happens in every frame while GameThread stands still for the drawing.
//
// When GameThread has worked out a frame, it signals that to the thread that draws and waits. That one gets the views ready and
// lets jobs find out what each of them sees. When these are done and what they noted down in the level is used up, a last job
// lets GameThread go on. This takes the time of all jobs in between, with where they came from, and logs every 300 frames of the
// world, all in ms after GameThread's signal:
//
//   the steps      when each was reached, on average
//   the jobs       those that took the most time meanwhile, and the larger ones among those that GameThread waits for: how many, from
//                  when to when on average, how much they worked, and how long they were ready before a thread took them. "Group" is
//                  the number of the view and the place in its list (hold_first.c)
//   the order      once, what those groups wait for
//   the way there  the jobs that led to the last one, each ready only through the one before it (by ending or by adding it): with
//                  when it was ready, began and ended. The most frequent ways; to make GameThread wait less, one of these has to
//                  be shorter or begin earlier
//   who was last   which job was the last to end in the group that GameThread waits for
//   the threads    how much each worked meanwhile, and how much of that for jobs of the game's server
//
// BG3_TURNS=2 also logs three whole frames per report (without jobs under 0.01 ms), each from the end of the drawing before it: a line for each job with its thread, when it
// began, ended and was ready (- if not known), how deep in another job, its function, group and queue, and who added it.
// tools/timeline.py draws it. BG3_TURNS=3 logs fifteen.
//
// Jobs are told apart by the address of their function. A job that waits for others does some of them itself meanwhile; that
// counts for those. Jobs that are still running when a frame is shown aren't seen, nor those that a few rarer loops run.
// Jobs that the game's systems start through each other don't say when they were ready.
//
// The game has no function for "a job begins", so the checks jump out of the middle of its loops, at places where the four
// instructions they replace work anywhere. Without BG3_TURNS nothing is changed.
// Not together with BG3_RENDER_SIZE, which has a check at one of these places.
// With BG3_HOLD_FIRST and BG3_AB=first:<seconds> each report is of one of the two ways.
#include "turns.h"
#include "hold_first.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, PLACES = 13 };
enum { WORKER_BEGINS, WORKER_ENDS, HELPER_BEGINS, HELPER_ENDS, WAITER_BEGINS, WAITER_BEGINS_2, WAITER_ENDS, ADDS, LAUNCHES, SIGNALS, WAITED, COLLECTS, OPENS };
#define SAVES {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */, \
               0xa9bf388d /* stp x13, x14, [x4, #-16]! */, 0xa9bf3083 /* stp x3, x12, [x4, #-16]! */}
#define CALLS {0xf81f8c97 /* str x23, [x4, #-8]! */, 0xb94002d0 /* ldr w16, [x22] */, 0x8b100290 /* add x16, x20, x16 */, 0xd63f0200 /* blr x16 */}
#define COUNTS(from) {from, 0x12800017 /* mov w23, #-1 */, 0xb8f702d9 /* ldaddal w23, w25, [x22] */, 0x7100073f /* cmp w25, #1 */}
static const struct { uint64_t fn; uint32_t at, other, is[4]; } place[PLACES] = { // other: where a branch among the four goes
    [WORKER_BEGINS] = {0x14249aba0, 0x398, 0x8a0, {0xf9001089 /* str x9, [x4, #32] */, 0xeb01001f /* cmp x0, x1 */, 0x54002801 /* b.ne */, 0x9100d15c /* add x28, x10, #52 */}},
    [WORKER_ENDS] = {0x14249aba0, 0x888, 0, COUNTS(0xaa0903f6 /* mov x22, x9 */)},
    [HELPER_BEGINS] = {0x142492000, 0x4c0, 0x5bc, {0xeb01001f, 0x540007c1 /* b.ne */, 0xaa0703ef /* mov x15, x7 */, 0x910040fc /* add x28, x7, #16 */}},
    [HELPER_ENDS] = {0x142492000, 0x6e0, 0, COUNTS(0xaa0c03f6 /* mov x22, x12 */)},
    [WAITER_BEGINS] = {0x142d1af20, 0x2a8, 0, CALLS},
    [WAITER_BEGINS_2] = {0x142d1af20, 0x6e4, 0, CALLS},
    [WAITER_ENDS] = {0x142d1b3d0, 0, 0, SAVES}, // (rdi: the group, rsi: the job)
    [ADDS] = {0x142931b30, 0, 0, SAVES},        // (rdi: the group, rsi: the job)
    [LAUNCHES] = {0x14249b830, 0, 0, SAVES},    // (rdi: the group)
    [SIGNALS] = {0x142d1b6e0, 0, 0, {0xa9bf7bfd, 0xaa0703fc /* mov x28, x7 */, 0x08dfff96 /* ldarb w22, [x28] */, 0xb3401ec0 /* bfxil x0, x22, #0, #8 */}},
    [WAITED] = {0x142d1af20, 0x50, 0, {0x9100a084 /* add x4, x4, #40 */, 0xa8c13083 /* ldp x3, x12, [x4], #16 */, 0xa8c1388d /* ldp x13, x14, [x4], #16 */, 0xa8c1148f /* ldp x15, x5, [x4], #16 */}},
    [COLLECTS] = {0x1436682f0, 0, 0, SAVES},
    [OPENS] = {0x142499c00, 0, 0, SAVES},
};
// Return addresses: GameThread's signal that a frame is worked out, its wait for the drawing, and the drawing's two waits for it.
static const uint64_t SIGNAL = 0x142d1b66f, GOES_ON = 0x142d1b695, DRAWS = 0x1425fee28, DRAWS_ON = 0x1425ff160;
static const uint64_t DRAWING = 0x1425fede0, DRAWING_END = 0x142602e10; // the whole function, which opens the groups
static const uint64_t LAST_JOB = 0x142490ff0;                  // it waits for the group SEEN and then lets GameThread go on
static const uint64_t SEEN = 0x147d209a0, LAST = 0x147d200c0; // where the game keeps that group, and the one with the last job
static const uint64_t WRAPS = 0x143357470;                     // a job that only calls another object

uint64_t bg3_turns_on[PLACES + 2]; // where to go on after each place; the last two: where the branches go
extern char bg3_turns_hooks[];
extern uint64_t g_bg3_moved;
extern volatile uint64_t bg3_played_from;
const char *bg3_thread_name(void);

#ifdef __APPLE__
#define SYM(s) "_" s
#define LOAD(r, n) "adrp x16, _bg3_turns_on@PAGE\n add x16, x16, _bg3_turns_on@PAGEOFF\n ldr " r ", [x16, #8*" n "]\n"
#else
#define SYM(s) s
#define LOAD(r, n) "adrp x16, bg3_turns_on\n add x16, x16, :lo12:bg3_turns_on\n ldr " r ", [x16, #8*" n "]\n"
#endif
// The game's registers are in x0 to x15 and v0 to v15, of which a C function may change most; so all are kept. x16 and x17 are
// free here, and x20 to x28 stay as they are over a call. The checks get to see x0 to x15.
#define HOOK(n, instead)                                                                                                           \
    ".p2align 9\n sub sp, sp, #656\n"                                                                                             \
    "stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n stp x8, x9, [sp, #64]\n"           \
    "stp x10, x11, [sp, #80]\n stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n str x30, [sp, #128]\n"                         \
    "stp q0, q1, [sp, #144]\n stp q2, q3, [sp, #176]\n stp q4, q5, [sp, #208]\n stp q6, q7, [sp, #240]\n"                          \
    "stp q8, q9, [sp, #272]\n stp q10, q11, [sp, #304]\n stp q12, q13, [sp, #336]\n stp q14, q15, [sp, #368]\n"                    \
    "stp q16, q17, [sp, #400]\n stp q18, q19, [sp, #432]\n stp q20, q21, [sp, #464]\n stp q22, q23, [sp, #496]\n"                  \
    "stp q24, q25, [sp, #528]\n stp q26, q27, [sp, #560]\n stp q28, q29, [sp, #592]\n stp q30, q31, [sp, #624]\n"                  \
    "mov w0, #" n "\n mov x1, sp\n bl " SYM("bg3_turns_at") "\n"                                                                   \
    "ldp q0, q1, [sp, #144]\n ldp q2, q3, [sp, #176]\n ldp q4, q5, [sp, #208]\n ldp q6, q7, [sp, #240]\n"                          \
    "ldp q8, q9, [sp, #272]\n ldp q10, q11, [sp, #304]\n ldp q12, q13, [sp, #336]\n ldp q14, q15, [sp, #368]\n"                    \
    "ldp q16, q17, [sp, #400]\n ldp q18, q19, [sp, #432]\n ldp q20, q21, [sp, #464]\n ldp q22, q23, [sp, #496]\n"                  \
    "ldp q24, q25, [sp, #528]\n ldp q26, q27, [sp, #560]\n ldp q28, q29, [sp, #592]\n ldp q30, q31, [sp, #624]\n"                  \
    "ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n ldp x8, x9, [sp, #64]\n"           \
    "ldp x10, x11, [sp, #80]\n ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n ldr x30, [sp, #128]\n"                         \
    "add sp, sp, #656\n" instead
#define THEN(n) LOAD("x16", n) "br x16\n"
#define SAVE "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n"
#define COUNT(from) "mov x22, " from "\n mov w23, #-1\n ldaddal w23, w25, [x22]\n cmp w25, #1\n"
#define CALL(n) "str x23, [x4, #-8]!\n" LOAD("x30", n) "ldr w16, [x22]\n add x16, x20, x16\n br x16\n" // which returns to there
__asm__(".text\n.p2align 9\n.globl " SYM("bg3_turns_hooks") "\n" SYM("bg3_turns_hooks") ":\n" // a hook every 512 bytes, in the order of the places
#ifndef __APPLE__
        ".arch_extension lse\n"
#endif
        HOOK("0", "str x9, [x4, #32]\n cmp x0, x1\n b.ne 1f\n add x28, x10, #52\n") THEN("0") "1: " THEN("13")
        HOOK("1", COUNT("x9")) THEN("1")
        HOOK("2", "cmp x0, x1\n b.ne 1f\n mov x15, x7\n add x28, x7, #16\n") THEN("2") "1: " THEN("14")
        HOOK("3", COUNT("x12")) THEN("3")
        HOOK("4", CALL("4"))
        HOOK("5", CALL("5"))
        HOOK("6", SAVE) THEN("6")
        HOOK("7", SAVE) THEN("7")
        HOOK("8", SAVE) THEN("8")
        HOOK("9", "stp x29, x30, [sp, #-16]!\n mov x28, x7\n ldarb w22, [x28]\n bfxil x0, x22, #0, #8\n") THEN("9")
        HOOK("10", "add x4, x4, #40\n ldp x3, x12, [x4], #16\n ldp x13, x14, [x4], #16\n ldp x15, x5, [x4], #16\n") THEN("10")
        HOOK("11", SAVE) THEN("11")
        HOOK("12", SAVE) THEN("12"));

enum { THREADS = 64, RING = 2048, DEPTH = 16, ADDED = 8192, GROUPS = 1024, KINDS = 256, HOLDERS = 32, SHOWN = 14, EVERY = 300, NAMES = 128, SEEN_GROUP = 0x10000, LAST_GROUP, NO_GROUP };
typedef struct {
    uint64_t run, group, ready, begin, end, inner, after; // inner: time in jobs done within it; after: the job that made it ready, by ending or adding it, or DRAWING
    const char *by; // the thread that added it
    int depth, added; // added: it was ready as soon as it was added
} Job;
typedef struct { char name[16]; Job done[RING], now[DEPTH]; uint32_t n, depth; uint64_t last_run; } Thread;
typedef struct { uint64_t signal, draws, draws_on, collects, opens, seen, last_ready, last_begins, last_ends, goes_on; } Frame; // see `step`
static const char *const step[] = {"the drawing wakes", "has the graphics chip's things ready", "gathers what changed", "opens the first view", "opens the group of what was seen",
                                   "the last job is ready", "begins", "ends", "GameThread goes on"};
enum { STEPS = sizeof step / sizeof *step };
static struct { const void *job; uint64_t at, after; const char *by; } g_added[ADDED]; // after: the job that its thread was at
static struct { const void *group; uint64_t at, after; } g_launched[GROUPS]; // after: the job that its thread had just ended, or DRAWING
static Thread *g_threads;
static uint32_t g_count;
static Frame g_frame, g_whole; // being measured, and the last that is over
static uint32_t g_ready;       // 1: g_whole is new
// The jobs that animate are in two groups with the same function. From one signal to the next, as those of the second come after GameThread
// goes on, and `look` ends there.
static const uint64_t ANIMATES = 0x14249bbe0, ANIMATED_BY[2] = {0x147c09dc8, 0x147d200c8};
static struct { uint64_t signal, last_begins, last_ends, next; } g_over; // the frame before the last signal
static uint32_t g_over_ready;
static struct { uint32_t n, before; double begin, end, work, first, last; } g_animates[3]; // of each group, and of any other; before: begun before the last job ended
static struct { uint64_t run; uint32_t n; double work, most; } g_helps[24]; // what GameThread did from the signal until the second group was through
static uint32_t g_overs;
static double g_last_job;

typedef struct { uint64_t run; int group, level, server, first; uint32_t n, late_n; double begin, end, work, late; } Kind;
typedef struct { uint64_t run; uint32_t n; } Holder;
enum { WAYS = 32, LONGEST = 12, WAYS_SHOWN = 3 };
typedef struct { uint64_t run[LONGEST]; double ready[LONGEST], begin[LONGEST], end[LONGEST]; uint32_t n; } Way; // the last job first
static Kind g_kinds[KINDS];
static Holder g_last_seen[HOLDERS];
static Way g_ways[WAYS];
static uint32_t g_other_ways;
static double g_steps[STEPS], g_busy[THREADS], g_servers[THREADS];
static uint32_t g_frames, g_lost;
// With BG3_AB, the longest jobs in the turns that are on and off: what they work per frame, whether GameThread waits for them or not.
enum { WATCHED = 6 };
static const uint64_t WATCH[WATCHED] = {0x1424e8540, 0x1423970d0, 0x142884800, 0x1423aae30, 0x1424d4b00, 0x142450da0};
static struct { uint32_t frames; double until, work[WATCHED]; } g_side[2];
// The groups of the views, looked up anew for every frame. is: the number of the view times 0x100 and the place; holds: GameThread waits for it.
static struct { uint64_t group; int is, holds; } g_names[NAMES];
static uint32_t g_named;

static uint32_t hash(const void *p, uint32_t of) { return (uint32_t)(((uint64_t)(uintptr_t)p >> 4) * 0x9e3779b97f4a7c15u >> 40) % of; }
static Thread *self(void) {
    static __thread Thread *me;
    static __thread int asked;
    if (asked) return me;
    asked = 1;
    const uint32_t i = __atomic_fetch_add(&g_count, 1, __ATOMIC_ACQ_REL);
    if (i >= THREADS) return NULL;
    snprintf(g_threads[i].name, sizeof g_threads[i].name, "%s", bg3_thread_name());
    return me = &g_threads[i];
}
static uint64_t global(uint64_t va) { return *(const volatile uint64_t *)(uintptr_t)(va + g_bg3_moved); }
static uint64_t of_job(const uint64_t *job) { // its function, without where the game was moved to
    uint64_t run = ((const uint64_t *)(uintptr_t)job[0])[2];
    if (run - g_bg3_moved == WRAPS && job[2]) run = ((const uint64_t *)(uintptr_t)*(const uint64_t *)(uintptr_t)job[2])[2];
    return run - g_bg3_moved;
}
void (*bg3_turns_begins)(uint64_t run);
static void begins(const uint64_t *job, const void *group, uint64_t now) {
    if (bg3_turns_begins) bg3_turns_begins(of_job(job));
    Thread *t = self();
    if (!t || t->depth++ >= DEPTH) return;
    Job *j = &t->now[t->depth - 1];
    *j = (Job){.run = of_job(job), .group = (uint64_t)(uintptr_t)group, .begin = now, .depth = (int)t->depth - 1};
    const uint32_t a = hash(job, ADDED), g = hash(group, GROUPS);
    if (__atomic_load_n(&g_added[a].job, __ATOMIC_ACQUIRE) != job) return;
    const uint64_t added = g_added[a].at, launched = g_launched[g].group == group ? g_launched[g].at : 0;
    const int late = launched > added && launched <= now;
    j->by = g_added[a].by, j->ready = late ? launched : added, j->after = late ? g_launched[g].after : g_added[a].after, j->added = !late;
    __atomic_store_n(&g_added[a].job, NULL, __ATOMIC_RELAXED);
    if (j->run == LAST_JOB) g_frame.last_ready = j->ready, g_frame.last_begins = now;
}
static void ends(uint64_t now) {
    Thread *t = self();
    if (!t || !t->depth || --t->depth >= DEPTH) return;
    Job *j = &t->now[t->depth];
    j->end = now, t->last_run = j->run;
    if (t->depth) t->now[t->depth - 1].inner += j->end - j->begin;
    if (j->run == LAST_JOB) g_frame.last_ends = now;
    t->done[t->n % RING] = *j;
    __atomic_store_n(&t->n, t->n + 1, __ATOMIC_RELEASE);
}
uint64_t bg3_turns_job(int *depth) {
    const Thread *t = g_threads ? self() : NULL;
    *depth = t ? (int)t->depth : 0;
    return t && t->depth && t->depth <= DEPTH ? t->now[t->depth - 1].run : 0;
}
static int drawing(uint64_t from) { return from >= DRAWING && from < DRAWING_END; }
static void launches(const uint8_t *group, uint64_t from, uint64_t now) {
    if ((*(const volatile uint32_t *)(const void *)(group + 4) & 3) != 1) return; // not open, or launched before
    for (const uint8_t *const *before = (const uint8_t *const *)(const void *)(group + 0x268); *before; before++)
        if ((*(const volatile uint32_t *)(const void *)(*before + 4) & 9) == 1) return; // one of the groups before it isn't done; that will try again
    const uint32_t i = hash(group, GROUPS);
    const Thread *t = self();
    g_launched[i].group = group, g_launched[i].at = now, g_launched[i].after = drawing(from) ? DRAWING : t ? t->last_run : 0;
    if ((uint64_t)(uintptr_t)group == global(SEEN)) g_frame.seen = now;
}
__attribute__((used)) void bg3_turns_at(int n, const uint64_t *x) {
    const uint64_t now = os_monotonic_ns();
    const uint64_t *stack = (const uint64_t *)(uintptr_t)x[4];
#define POINTER(r) ((const void *)(uintptr_t)x[r])
    switch (n) {
    case WORKER_BEGINS: begins(POINTER(10), POINTER(9), now); break;
    case HELPER_BEGINS: begins(POINTER(7), POINTER(12), now); break;
    case WAITER_BEGINS: case WAITER_BEGINS_2: begins(POINTER(13), POINTER(5), now); break;
    case WORKER_ENDS: case HELPER_ENDS: case WAITER_ENDS: ends(now); break;
    case ADDS: {
        const uint32_t i = hash(POINTER(6), ADDED);
        const Thread *t = self();
        g_added[i].at = now, g_added[i].by = t ? t->name : "";
        g_added[i].after = drawing(stack[0] - g_bg3_moved) ? DRAWING : t && t->depth && t->depth <= DEPTH ? t->now[t->depth - 1].run : 0;
        __atomic_store_n(&g_added[i].job, POINTER(6), __ATOMIC_RELEASE);
        break;
    }
    case LAUNCHES: launches(POINTER(7), stack[0] - g_bg3_moved, now); break;
    case SIGNALS:
        if (stack[0] - g_bg3_moved == SIGNAL && g_frame.signal && !__atomic_load_n(&g_over_ready, __ATOMIC_ACQUIRE)) {
            g_over.signal = g_frame.signal, g_over.last_begins = g_frame.last_begins, g_over.last_ends = g_frame.last_ends, g_over.next = now;
            __atomic_store_n(&g_over_ready, 1, __ATOMIC_RELEASE);
        }
        if (stack[0] - g_bg3_moved == SIGNAL) memset(&g_frame, 0, sizeof g_frame), g_frame.signal = now;
        break;
    case WAITED: {
        const uint64_t back = stack[(0x28 + 6 * 8) / 8] - g_bg3_moved; // above its frame and the six registers it saved
        if (back == DRAWS) g_frame.draws = now;
        else if (back == DRAWS_ON) g_frame.draws_on = now;
        else if (back == GOES_ON && g_frame.signal) {
            g_frame.goes_on = now;
            if (!__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) g_whole = g_frame, __atomic_store_n(&g_ready, 1, __ATOMIC_RELEASE);
        }
        break;
    }
    case COLLECTS: g_frame.collects = now; break;
    case OPENS: if (!g_frame.opens) g_frame.opens = now; break;
    }
}

static double ms(uint64_t from, uint64_t to) { return to > from ? (double)(to - from) / 1e6 : 0; }
static void hold(Holder *of, uint64_t run) {
    for (int i = 0; run && i < HOLDERS; i++)
        if (of[i].run == run || !of[i].n) { of[i].run = run, of[i].n++; return; }
}
static void name(unsigned char *group, unsigned view, unsigned place, int holds, void *with) {
    (void)with;
    if (g_named < NAMES) g_names[g_named].group = (uint64_t)(uintptr_t)group, g_names[g_named].holds = holds, g_names[g_named++].is = (int)(view * 0x100 + place);
}
static int name_of(uint64_t group) {
    for (uint32_t i = 0; i < g_named; i++) if (g_names[i].group == group) return g_names[i].is;
    return NO_GROUP;
}
static int holds(int is) {
    for (uint32_t i = 0; i < g_named; i++) if (g_names[i].is == is) return g_names[i].holds;
    return 0;
}
static void tell_order(void) { // once: what the views' groups wait for
    char text[2000];
    int n = snprintf(text, sizeof text, "[turns] the groups of the views, in queue, after which others (* holds GameThread up):");
    for (uint32_t i = 1; i < g_named && n < 1900; i++) {
        const uint64_t *of = (const uint64_t *)(uintptr_t)(g_names[i].group + 0x268);
        n += snprintf(text + n, sizeof text - (size_t)n, " %x%s %d", (unsigned)g_names[i].is, g_names[i].holds ? "*" : "", *(const int *)(uintptr_t)(g_names[i].group + 0x264));
        for (int k = 0; k < 8 && of[k] && n < 1900; k++) n += snprintf(text + n, sizeof text - (size_t)n, "%c%x", k ? ',' : ':', (unsigned)name_of(of[k]));
        n += snprintf(text + n, sizeof text - (size_t)n, ";");
    }
    fprintf(stderr, "%s\n", text);
}
static Kind *kind(const Job *j) {
    const int server = j->by && !strncmp(j->by, "Server", 6);
    const int level = *(const volatile int *)(uintptr_t)(j->group + 0x264); // which of the pool's queues: 0 goes first
    const int named = name_of(j->group);
    for (uint32_t i = (uint32_t)(j->run * 0x9e3779b97f4a7c15u >> 40) % KINDS, tries = 0; tries < KINDS; tries++, i = (i + 1) % KINDS) {
        Kind *k = &g_kinds[i];
        if (!k->run) *k = (Kind){.run = j->run, .group = named, .level = level, .server = server};
        if (k->run == j->run && k->group == named && k->level == level && k->server == server) return k;
    }
    g_lost++;
    return NULL;
}
// The job that made this one ready: of those with the right function the one that was running then, or the last to end before.
static int before(const Job *j, Job *out) {
    const uint32_t threads = __atomic_load_n(&g_count, __ATOMIC_ACQUIRE);
    int found = 0;
    for (uint32_t t = 0; j->after && t < threads && t < THREADS; t++) {
        const uint32_t n = __atomic_load_n(&g_threads[t].n, __ATOMIC_ACQUIRE);
        for (uint32_t i = n; i && n - i < RING - 64; i--) {
            const Job b = g_threads[t].done[(i - 1) % RING];
            if (!b.depth && b.end + 50000000 < j->ready) break;
            if (b.run != j->after || (j->added ? b.begin > j->ready || b.end < j->ready : b.end > j->ready) || (found && b.end < out->end)) continue;
            *out = b, found = 1;
        }
    }
    return found;
}
static void follow(uint64_t a, uint64_t opens) { // back to the first job after the drawing opened the first view
    const uint32_t threads = __atomic_load_n(&g_count, __ATOMIC_ACQUIRE);
    Job j = {0};
    for (uint32_t t = 0; t < threads && t < THREADS; t++) {
        const uint32_t n = __atomic_load_n(&g_threads[t].n, __ATOMIC_ACQUIRE);
        for (uint32_t i = n; i && n - i < RING - 64; i--) {
            const Job b = g_threads[t].done[(i - 1) % RING];
            if (b.end <= a) break;
            if (b.run == LAST_JOB && b.begin >= a) j = b;
        }
    }
    Way w = {0};
    for (int k = 0; k < LONGEST && j.run; k++) {
        w.run[k] = j.run, w.ready[k] = ms(a, j.ready), w.begin[k] = ms(a, j.begin), w.end[k] = ms(a, j.end);
        Job b;
        if (j.ready <= opens || !before(&j, &b) || b.begin < opens) break;
        j = b;
    }
    if (!w.run[0]) return;
    for (int i = 0; i < WAYS; i++) {
        Way *g = &g_ways[i];
        if (g->n && memcmp(g->run, w.run, sizeof w.run)) continue;
        memcpy(g->run, w.run, sizeof w.run), g->n++;
        for (int k = 0; k < LONGEST; k++) g->ready[k] += w.ready[k], g->begin[k] += w.begin[k], g->end[k] += w.end[k];
        return;
    }
    g_other_ways++;
}
static void look(const Frame *f) {
    const uint64_t a = f->signal, z = f->goes_on, at[STEPS] = {f->draws, f->draws_on, f->collects, f->opens, f->seen, f->last_ready, f->last_begins, f->last_ends, z};
    for (int i = 0; i < STEPS; i++) if (at[i] < a) return; // cut short, or the game drew it in another way
    for (int i = 0; i < STEPS; i++) g_steps[i] += ms(a, at[i]);
    const int side = bg3_ab_side() != 0;
    g_frames++, g_side[side].frames++, g_side[side].until += ms(a, z), follow(a, f->opens);
    g_named = 0, name((unsigned char *)(uintptr_t)global(SEEN), 0, SEEN_GROUP, 1, NULL), name((unsigned char *)(uintptr_t)global(LAST), 0, LAST_GROUP, 1, NULL);
    bg3_view_groups(name, NULL);
    uint64_t last = 0, last_run = 0;
    const uint32_t threads = __atomic_load_n(&g_count, __ATOMIC_ACQUIRE);
    for (uint32_t t = 0; t < threads && t < THREADS; t++) {
        const uint32_t n = __atomic_load_n(&g_threads[t].n, __ATOMIC_ACQUIRE);
        for (uint32_t i = n; i && n - i < RING - 64; i--) { // the oldest may be written over meanwhile
            const Job j = g_threads[t].done[(i - 1) % RING];
            if (j.end <= a) break;
            if (j.begin >= z) continue;
            const uint64_t from = j.begin > a ? j.begin : a, to = j.end < z ? j.end : z;
            const double all = ms(from, to), inside = j.end > j.begin ? (double)j.inner / (double)(j.end - j.begin) : 0; // of a job cut off here, the same part
            if (!j.depth) g_busy[t] += all, g_servers[t] += j.by && !strncmp(j.by, "Server", 6) ? all : 0;
            if (j.group == global(SEEN) && j.end > last && j.end <= z) last = j.end, last_run = j.run;
            for (int w = 0; w < WATCHED; w++) if (j.run == WATCH[w]) g_side[side].work[w] += all * (1 - inside);
            Kind *k = kind(&j);
            if (!k) continue;
            k->n++, k->begin += ms(a, j.begin), k->end += ms(a, j.end), k->work += all * (1 - inside);
            if (j.ready) k->late_n++, k->late += ms(j.ready > a ? j.ready : a, j.begin);
        }
    }
    hold(g_last_seen, last_run);
}
static int g_lines; // how many frames from one that is logged whole to the next; 0: none
static void tell_lines(const Frame *f, uint64_t from) { // from: the end of the drawing before
    const uint64_t a = f->signal, z = f->goes_on;
    fprintf(stderr, "[line] frame from %.3f to %.3f, opens %.3f, last begins %.3f\n", -ms(from, a), ms(a, z), ms(a, f->opens), ms(a, f->last_begins));
    for (uint32_t t = 0, threads = __atomic_load_n(&g_count, __ATOMIC_ACQUIRE); t < threads && t < THREADS; t++) {
        const uint32_t n = __atomic_load_n(&g_threads[t].n, __ATOMIC_ACQUIRE);
        for (uint32_t i = n; i && n - i < RING - 64; i--) {
            const Job j = g_threads[t].done[(i - 1) % RING];
            if (j.end <= from) break;
            if (j.begin >= z || j.end - j.begin < 10000) continue;
            char name[16], by[16], ready[24] = "-";
            snprintf(name, sizeof name, "%s", g_threads[t].name), snprintf(by, sizeof by, "%s", j.by && *j.by ? j.by : "-");
            for (char *c = name; *c; c++) if (*c == ' ') *c = '_';
            for (char *c = by; *c; c++) if (*c == ' ') *c = '_';
            if (j.ready) snprintf(ready, sizeof ready, "%.3f", ((double)j.ready - (double)a) / 1e6);
            fprintf(stderr, "[line] %s %.3f %.3f %s %d %llx %x %d %s\n", name, ((double)j.begin - (double)a) / 1e6, ((double)j.end - (double)a) / 1e6, ready, j.depth,
                    (unsigned long long)j.run, (unsigned)name_of(j.group), *(const volatile int *)(uintptr_t)(j.group + 0x264), by);
        }
    }
}
static void look_animates(void) {
    const uint64_t a = g_over.signal, z = g_over.next, last = g_over.last_ends;
    uint64_t through = a;
    if (last < a) return; // drawn in another way
    g_overs++, g_last_job += ms(a, last);
    for (int turn = 0; turn < 2; turn++)
        for (uint32_t t = 0; t < g_count && t < THREADS; t++) {
            if (turn && strcmp(g_threads[t].name, "GameThread")) continue;
            const uint32_t n = __atomic_load_n(&g_threads[t].n, __ATOMIC_ACQUIRE);
            for (uint32_t i = n; i && n - i < RING - 64; i--) {
                const Job j = g_threads[t].done[(i - 1) % RING];
                if (j.end <= a) break;
                if (j.begin < a || j.begin >= z) continue;
                if (!turn && j.run == ANIMATES) {
                    const int w = j.group == global(ANIMATED_BY[0]) ? 0 : j.group == global(ANIMATED_BY[1]) ? 1 : 2;
                    const double from = ms(a, j.begin), to = ms(a, j.end);
                    if (!g_animates[w].n || from < g_animates[w].first) g_animates[w].first = from;
                    if (to > g_animates[w].last) g_animates[w].last = to;
                    g_animates[w].n++, g_animates[w].before += j.begin < last, g_animates[w].begin += from, g_animates[w].end += to, g_animates[w].work += to - from;
                    if (w == 1 && j.end > through) through = j.end;
                }
                if (turn && !j.depth && j.begin < through)
                    for (int k = 0; k < 24; k++)
                        if (g_helps[k].run == j.run || !g_helps[k].run) {
                            const double took = ms(j.begin, j.end);
                            g_helps[k].run = j.run, g_helps[k].n++, g_helps[k].work += took;
                            if (took > g_helps[k].most) g_helps[k].most = took;
                            break;
                        }
            }
        }
    if (g_overs < EVERY) return;
    static const char *const which[3] = {"7c09dc8", "7d200c8", "another group"};
    for (int w = 0; w < 3; w++)
        if (g_animates[w].n)
            fprintf(stderr, "[turns] animations in %s: %.2f times, on average from %.2f to %.2f, at the earliest %.2f, at the latest %.2f, worked %.3f in all; %u of %u begun before the last job had ended (%.2f)\n", which[w], (double)g_animates[w].n / g_overs, g_animates[w].begin / g_animates[w].n,
                    g_animates[w].end / g_animates[w].n, g_animates[w].first, g_animates[w].last, g_animates[w].work / g_overs, g_animates[w].before, g_animates[w].n, g_last_job / g_overs);
    char text[1200];
    int l = snprintf(text, sizeof text, "[turns] GameThread itself until those were through (times, ms, longest):");
    for (int k = 0; k < 24 && g_helps[k].run && l < 1100; k++) l += snprintf(text + l, sizeof text - (size_t)l, " %llx %.2f %.2f %.1f;", (unsigned long long)g_helps[k].run, (double)g_helps[k].n / g_overs, g_helps[k].work / g_overs, g_helps[k].most);
    fprintf(stderr, "%s\n", text);
    memset(g_animates, 0, sizeof g_animates), memset(g_helps, 0, sizeof g_helps), g_overs = 0, g_last_job = 0;
}
static void tell_holders(const char *what, const Holder *of) {
    char text[600];
    int n = snprintf(text, sizeof text, "[turns] %s", what);
    for (int i = 0; i < HOLDERS && of[i].n && n < 500; i++) n += snprintf(text + n, sizeof text - (size_t)n, "%s %llx %.0f%%", i ? "," : "", (unsigned long long)of[i].run, 100.0 * of[i].n / g_frames);
    fprintf(stderr, "%s\n", text);
}
static void forget(void) {
    memset(g_kinds, 0, sizeof g_kinds), memset(g_ways, 0, sizeof g_ways), memset(g_last_seen, 0, sizeof g_last_seen);
    memset(g_steps, 0, sizeof g_steps), memset(g_busy, 0, sizeof g_busy), memset(g_servers, 0, sizeof g_servers), g_frames = g_lost = g_other_ways = 0;
}
static void tell(void) {
    const double n = g_frames;
    static int told;
    if (!told) told = 1, tell_order();
    char text[1200];
    int l = snprintf(text, sizeof text, "[turns] %u frames%s, ms after GameThread's signal:", g_frames, bg3_hold_first_off() ? "" : " with the longest way first");
    for (int i = 0; i < STEPS; i++) l += snprintf(text + l, sizeof text - (size_t)l, "%s %s %.2f", i ? "," : "", step[i], g_steps[i] / n);
    fprintf(stderr, "%s\n", text);
    for (int i = 0; i < SHOWN + KINDS; i++) {
        Kind *k = NULL;
        for (int c = 0; c < KINDS; c++) // the largest, and then what else is in the two groups
            if (g_kinds[c].n && (i < SHOWN || (holds(g_kinds[c].group) && g_kinds[c].work / n >= 0.02)) && (!k || g_kinds[c].work > k->work)) k = &g_kinds[c];
        if (!k) break;
        char group[24] = "";
        if (k->group < SEEN_GROUP) snprintf(group, sizeof group, " (group %03x)", (unsigned)k->group);
        fprintf(stderr, "[turns] job %llx%s%s, queue %d: %.2f times, from %.2f to %.2f, worked %.3f in all; ready for %.3f before it began%s\n", (unsigned long long)k->run,
                k->group == SEEN_GROUP ? " (what was seen)" : k->group == LAST_GROUP ? " (last)" : group, k->server ? " of the server" : "", k->level, k->n / n, k->begin / k->n, k->end / k->n, k->work / n,
                k->late_n ? k->late / k->late_n : 0, k->late_n ? "" : " (not known)");
        k->n = 0;
    }
    for (int i = 0; i < WAYS_SHOWN; i++) {
        Way *w = &g_ways[0];
        for (int k = 1; k < WAYS; k++) if (g_ways[k].n > w->n) w = &g_ways[k];
        if (!w->n) break;
        l = snprintf(text, sizeof text, "[turns] the way there, %.0f%% (ready, began, ended):", 100.0 * w->n / n);
        for (int k = LONGEST - 1; k >= 0; k--)
            if (w->run[k]) l += snprintf(text + l, sizeof text - (size_t)l, " %llx %.2f %.2f %.2f%s", (unsigned long long)w->run[k], w->ready[k] / w->n, w->begin[k] / w->n, w->end[k] / w->n, k ? ";" : "");
        fprintf(stderr, "%s\n", text);
        w->n = 0;
    }
    tell_holders("the last to end of what was seen:", g_last_seen);
    l = snprintf(text, sizeof text, "[turns] worked meanwhile (of that for the server):");
    for (uint32_t t = 0; t < g_count && t < THREADS && l < 1100; t++)
        if (g_busy[t] / n >= 0.01) l += snprintf(text + l, sizeof text - (size_t)l, " %s %.2f (%.2f);", g_threads[t].name, g_busy[t] / n, g_servers[t] / n);
    fprintf(stderr, "%s%s\n", text, g_lost ? " too many kinds of jobs" : g_other_ways ? " more ways than there is room for" : "");
    for (int s = 0; s < 2 && g_side[0].frames && g_side[1].frames; s++) {
        l = snprintf(text, sizeof text, "[turns] %s: %u frames, GameThread goes on %.2f", s ? "off" : "on", g_side[s].frames, g_side[s].until / g_side[s].frames);
        for (int w = 0; w < WATCHED; w++) l += snprintf(text + l, sizeof text - (size_t)l, ", %llx %.3f", (unsigned long long)WATCH[w], g_side[s].work[w] / g_side[s].frames);
        fprintf(stderr, "%s\n", text);
    }
    memset(g_side, 0, sizeof g_side);
    forget();
}
void bg3_turns_frame(void) {
    if (g_threads && __atomic_load_n(&g_over_ready, __ATOMIC_ACQUIRE)) {
        if (bg3_played_from) look_animates();
        __atomic_store_n(&g_over_ready, 0, __ATOMIC_RELEASE);
    }
    if (!g_threads || !__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) return;
    const Frame f = g_whole;
    __atomic_store_n(&g_ready, 0, __ATOMIC_RELEASE);
    if (!bg3_played_from) return; // the world is also drawn behind the loading screen
    static int first, settle;
    if (first != !bg3_hold_first_off()) first = !first, settle = 20, forget(); // the other way from now on
    if (settle && settle--) return;
    static uint64_t last_end;
    const uint32_t had = g_frames;
    look(&f);
    if (g_lines && g_frames > had && g_frames % (uint32_t)g_lines == 0 && last_end && f.signal > last_end && f.signal - last_end < 100000000) tell_lines(&f, last_end);
    last_end = f.goes_on;
    if (g_frames >= EVERY) tell();
}

int bg3_turns_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_TURNS");
    if (!e || !*e || !strcmp(e, "0")) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t at[PLACES];
    uint32_t found = 0;
    for (uint32_t i = 0; i < fns; i++)
        for (int k = 0; k < PLACES; k++)
            if (f[i].va == place[k].fn) at[k] = (uint64_t)f[i].off + place[k].at, found |= 1u << k;
    int fits = found == (1u << PLACES) - 1;
    for (int k = 0; fits && k < PLACES; k++) {
        fits = at[k] + 16 <= code_size && !memcmp(code + at[k], place[k].is, 16);
        if (!fits) fprintf(stderr, "[turns] %llx+%x has other code; BG3_RENDER_SIZE changes some of these places\n", (unsigned long long)place[k].fn, place[k].at);
    }
    if (!fits || !(g_threads = calloc(THREADS, sizeof *g_threads))) {
        fprintf(stderr, "[turns] %s; nothing is measured\n", fits ? "no memory" : "the game's code isn't what was expected");
        return 0;
    }
    for (int k = 0; k < PLACES; k++) {
        const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
        const uint64_t to = (uint64_t)(uintptr_t)(bg3_turns_hooks + 512 * k);
        memcpy(code + at[k], jump, 8), memcpy(code + at[k] + 8, &to, 8);
        bg3_turns_on[k] = runs_at + at[k] + 16;
    }
    bg3_turns_on[PLACES] = runs_at + at[WORKER_BEGINS] - place[WORKER_BEGINS].at + place[WORKER_BEGINS].other;
    bg3_turns_on[PLACES + 1] = runs_at + at[HELPER_BEGINS] - place[HELPER_BEGINS].at + place[HELPER_BEGINS].other;
    g_lines = atoi(e) == 2 ? EVERY / 3 : atoi(e) > 2 ? EVERY / 15 : 0; // every so many frames
    fprintf(stderr, "[turns] measures what runs while GameThread waits for the drawing\n");
    return 1;
}
