// The measurement of what runs while GameThread stands still: that the checks leave every register and the memory as the game's own
// instructions would, and what comes out for a frame with a few jobs.
#include "../platform/os/os.h"
#include "../runtime/src/turns.c"
#include <assert.h>
#include <unistd.h>

volatile uint64_t bg3_played_from = 1;
uint64_t g_bg3_moved;
static int g_first, g_views;
int bg3_ab_side(void) { return 0; }
int bg3_hold_first_off(void) { return !g_first; }
static __thread const char *t_name = "main";
const char *bg3_thread_name(void) { return t_name; }

enum { SIZE = 0x10000 };
typedef struct { uint64_t x[31]; double v[32][2]; uint64_t stack[64], own[16]; } State; // own: what was pushed on the thread's stack
static OsCode g_place;
static uint32_t g_target[2]; // where the translated code keeps the way to a function: as an offset

static State run(const uint8_t *code, State in) {
    static uint64_t x[33];
    static double v[32][2];
    static uint64_t guest[64], own[64] __attribute__((aligned(16)));
    memcpy(x, in.x, sizeof in.x), memcpy(v, in.v, sizeof v), memcpy(guest, in.stack, sizeof guest), memset(own, 0, sizeof own);
    x[4] = (uint64_t)(uintptr_t)(guest + 32), x[31] = (uint64_t)(uintptr_t)code;
    static uint64_t *all[2];
    all[0] = (uint64_t *)(void *)v, all[1] = own;
    register uint64_t *x21 __asm__("x21") = x;
    register uint64_t **x25 __asm__("x25") = all;
    __asm__ volatile(
        "stp x29, x30, [sp, #-32]!\n str x25, [sp, #16]\n ldr x19, [x25]\n mov x24, sp\n"
        "ldp q0, q1, [x19]\n ldp q2, q3, [x19, #32]\n ldp q4, q5, [x19, #64]\n ldp q6, q7, [x19, #96]\n"
        "ldp q8, q9, [x19, #128]\n ldp q10, q11, [x19, #160]\n ldp q12, q13, [x19, #192]\n ldp q14, q15, [x19, #224]\n"
        "ldp q16, q17, [x19, #256]\n ldp q18, q19, [x19, #288]\n ldp q20, q21, [x19, #320]\n ldp q22, q23, [x19, #352]\n"
        "ldp q24, q25, [x19, #384]\n ldp q26, q27, [x19, #416]\n ldp q28, q29, [x19, #448]\n ldp q30, q31, [x19, #480]\n"
        "ldr x27, [x21, #248]\n ldp x22, x23, [x21, #176]\n ldr x20, [x21, #160]\n ldr x28, [x21, #224]\n ldr x25, [x21, #200]\n"
        "ldp x0, x1, [x21]\n ldp x2, x3, [x21, #16]\n ldp x4, x5, [x21, #32]\n ldp x6, x7, [x21, #48]\n"
        "ldp x8, x9, [x21, #64]\n ldp x10, x11, [x21, #80]\n ldp x12, x13, [x21, #96]\n ldp x14, x15, [x21, #112]\n"
        "mov x29, #0x29\n mov x30, #0x30\n adr x26, 1f\n br x27\n"
        "1: mrs x27, nzcv\n mov x16, sp\n sub x16, x24, x16\n str x16, [x21, #256]\n str x27, [x21, #240]\n"
        "stp x0, x1, [x21]\n stp x2, x3, [x21, #16]\n stp x4, x5, [x21, #32]\n stp x6, x7, [x21, #48]\n"
        "stp x8, x9, [x21, #64]\n stp x10, x11, [x21, #80]\n stp x12, x13, [x21, #96]\n stp x14, x15, [x21, #112]\n"
        "stp x22, x23, [x21, #176]\n str x20, [x21, #160]\n str x28, [x21, #224]\n str x25, [x21, #200]\n"
        "stp q0, q1, [x19]\n stp q2, q3, [x19, #32]\n stp q4, q5, [x19, #64]\n stp q6, q7, [x19, #96]\n"
        "stp q8, q9, [x19, #128]\n stp q10, q11, [x19, #160]\n stp q12, q13, [x19, #192]\n stp q14, q15, [x19, #224]\n"
        "stp q16, q17, [x19, #256]\n stp q18, q19, [x19, #288]\n stp q20, q21, [x19, #320]\n stp q22, q23, [x19, #352]\n"
        "stp q24, q25, [x19, #384]\n stp q26, q27, [x19, #416]\n stp q28, q29, [x19, #448]\n stp q30, q31, [x19, #480]\n"
        "ldp x0, x1, [sp]\n ldr x2, [x24, #16]\n ldr x2, [x2, #8]\n stp x0, x1, [x2]\n mov sp, x24\n ldp x29, x30, [sp], #32\n"
        : "+r"(x21), "+r"(x25) :
        : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x19", "x20",
          "x22", "x23", "x24", "x26", "x27", "x28", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12", "v13", "v14",
          "v15", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31", "cc", "memory");
    State out = {0};
    memcpy(out.x, x, sizeof out.x), memcpy(out.v, v, sizeof v), memcpy(out.stack, guest, sizeof guest);
    out.own[0] = x[32], out.own[1] = x[32] ? own[0] : 0, out.own[2] = x[32] ? own[1] : 0;
    return out;
}

// ---- a frame
static struct { uint64_t of[0x300 / 8]; } g_groups_here[3]; // the one of what was seen, the last one, and another
static uint8_t g_globals[0x1000] __attribute__((aligned(16)));
static uint64_t g_kinds_of_jobs[5][3]; // vtables
typedef struct { uint64_t *is, group, inner; } GameJob;
void bg3_view_groups(void (*each)(unsigned char *, unsigned, unsigned, int, void *), void *with) {
    if (g_views) each((unsigned char *)&g_groups_here[2], 1, 0x58, 1, with), each((unsigned char *)&g_groups_here[2] + 8, 1, 0x10, 0, with);
}
static void put(uint32_t *flags, uint32_t to) { *flags = to; }
static uint32_t *flags(int g) { return (uint32_t *)(void *)&g_groups_here[g] + 1; }
static void at(int n, int r1, const void *p1, int r2, const void *p2, uint64_t back) {
    uint64_t x[16] = {0}, stack[16] = {0};
    stack[n == WAITED ? 11 : 0] = back + g_bg3_moved;
    x[4] = (uint64_t)(uintptr_t)stack, x[r1] = (uint64_t)(uintptr_t)p1;
    if (p2) x[r2] = (uint64_t)(uintptr_t)p2;
    bg3_turns_at(n, x);
}
static void some(void) { os_sleep_ns(2000000); }
static void frame(void) {
    static GameJob seen, last, other, wrapped;
    static uint64_t *holder;
    seen.is = g_kinds_of_jobs[0], last.is = g_kinds_of_jobs[1], other.is = g_kinds_of_jobs[2], wrapped.is = g_kinds_of_jobs[3];
    holder = g_kinds_of_jobs[4], wrapped.inner = (uint64_t)(uintptr_t)&holder;
    for (int g = 0; g < 3; g++) put(flags(g), 1);
    const void *s = &g_groups_here[0], *l = &g_groups_here[1], *o = &g_groups_here[2];
    at(SIGNALS, 7, NULL, 0, NULL, 0x142d1b65d); // another signal
    at(SIGNALS, 7, NULL, 0, NULL, SIGNAL);
    some(), at(WAITED, 0, NULL, 0, NULL, DRAWS), at(WAITED, 0, NULL, 0, NULL, DRAWS_ON), at(COLLECTS, 0, NULL, 0, NULL, 0);
    at(ADDS, 7, o, 6, &other, 0), at(ADDS, 7, o, 6, &wrapped, 0);
    some(), at(OPENS, 0, NULL, 0, NULL, 0), at(OPENS, 0, NULL, 0, NULL, 0), at(LAUNCHES, 7, o, 0, NULL, DRAWING + 5), put(flags(2), 3);
    at(ADDS, 7, l, 6, &last, 0), at(LAUNCHES, 7, l, 0, NULL, DRAWING + 9); // the one before it isn't done
    at(LAUNCHES, 7, s, 0, NULL, DRAWING + 9), put(flags(0), 3);
    some(), at(WORKER_BEGINS, 10, &other, 9, o, 0), at(ADDS, 7, s, 6, &seen, 0);
    some(), at(HELPER_BEGINS, 7, &wrapped, 12, o, 0), some(), at(HELPER_ENDS, 12, o, 0, NULL, 0); // done while the other waits
    at(WORKER_ENDS, 9, o, 0, NULL, 0), put(flags(2), 7 + 8 + 16);
    at(LAUNCHES, 7, l, 0, NULL, 0), put(flags(1), 3);
    some(), at(WAITER_BEGINS, 13, &last, 5, l, 0), at(WAITER_BEGINS_2, 13, &seen, 5, s, 0), some(), at(WAITER_ENDS, 7, s, 6, &seen, 0), at(WAITER_ENDS, 7, l, 6, &last, 0);
    at(WAITED, 0, NULL, 0, NULL, 0x142000000), assert(!g_ready); // another wait
    at(WAITED, 0, NULL, 0, NULL, GOES_ON), assert(g_ready);
}
static const Kind *of(uint64_t run) {
    const Kind *k = NULL;
    for (int i = 0; i < KINDS; i++) if (g_kinds[i].run == run && g_kinds[i].n) assert(!k), k = &g_kinds[i];
    assert(k);
    return k;
}

int main(void) {
    static uint8_t meta[HEADER + PLACES * sizeof(Fn)];
    assert(!os_code_alloc(&g_place, SIZE));
    uint8_t *const code = g_place.rw, *const runs = (uint8_t *)(uintptr_t)g_place.exec;
    const uint32_t none = 0xd503201f, back = 0xd61f0340 /* br x26 */, there[3] = {0xd2800f6b /* mov x11, #123 */, back, back}, ret = 0xd65f03c0;
    for (int i = 0; i < SIZE; i += 4) memcpy(code + i, &back, 4);
    // Every function has its own page, and after each place it goes back. The game's instructions once more, without a check, are far
    // behind: at SIZE / 2.
    uint64_t seen[PLACES];
    int fns = 0;
    for (int half = 0; half < 2; half++)
        for (int k = 0; k < PLACES; k++) {
            int same = 0;
            while (place[same].fn != place[k].fn) same++;
            const uint32_t from = (uint32_t)(half * SIZE / 2 + same * 0x900);
            memcpy(code + from + place[k].at, place[k].is, 16);
            if (place[k].other) memcpy(code + from + place[k].other, there, sizeof there);
            if (half) continue;
            seen[k] = from;
            if (same == k) memcpy(meta + HEADER + fns++ * sizeof(Fn), &(Fn){place[k].fn, from, 0}, sizeof(Fn));
        }
    memcpy(code + SIZE - 8, &none, 4), memcpy(code + SIZE - 4, &ret, 4); // what is called
    static uint8_t before[SIZE];
    memcpy(before, code, SIZE);
    assert(!bg3_turns_code(meta, (uint32_t)fns, code, SIZE, (uint64_t)(uintptr_t)runs) && !memcmp(before, code, SIZE)); // nobody asked for it
    bg3_turns_frame();
    setenv("BG3_TURNS", "1", 1);
    memcpy(code + seen[ADDS], &none, 4), memcpy(before, code, SIZE);
    assert(!bg3_turns_code(meta, (uint32_t)fns, code, SIZE, (uint64_t)(uintptr_t)runs) && !memcmp(before, code, SIZE)); // something else is there
    memcpy(code + seen[ADDS], place[ADDS].is, 4);
    assert(!bg3_turns_code(meta, (uint32_t)fns - 1, code, SIZE, (uint64_t)(uintptr_t)runs)); // one is missing
    assert(bg3_turns_code(meta, (uint32_t)fns, code, SIZE, (uint64_t)(uintptr_t)runs));
    assert(!os_code_seal(&g_place));

    // The game's variables that hold the two groups lie in g_globals from now on.
    g_bg3_moved = (uint64_t)(uintptr_t)g_globals - LAST;
    for (int g = 0; g < 2; g++) memcpy(g_globals + (g ? 0 : SEEN - LAST), &(const void *){&g_groups_here[g]}, 8);
    static const void *before_last[2] = {&g_groups_here[2]};
    memcpy((uint8_t *)&g_groups_here[1] + 0x268, before_last, 16);
    memcpy((uint8_t *)&g_groups_here[0] + 0x264, &(int){2}, 4);
    const uint64_t runs_of[5] = {0x142222220, LAST_JOB, 0x143333330, WRAPS, 0x144444440};
    for (int i = 0; i < 5; i++) g_kinds_of_jobs[i][2] = runs_of[i] + g_bg3_moved;

    static uint8_t event[16];
    static GameJob job;
    job.is = g_kinds_of_jobs[0];
    g_target[0] = (uint32_t)(SIZE - 8);
    for (int k = 0; k < PLACES; k++)
        for (int way = 0; way < 2; way++) { // the branch is taken or not
            State in = {0}, out[2];
            for (int i = 0; i < 31; i++) in.x[i] = 0x1111111111111111u * (unsigned)(i % 15 + 1);
            for (int i = 0; i < 32; i++) in.v[i][0] = i + 0.5, in.v[i][1] = -i;
            for (int i = 0; i < 64; i++) in.stack[i] = 0x77000 + (unsigned)i;
            const uint64_t group = (uint64_t)(uintptr_t)&g_groups_here[2], j = (uint64_t)(uintptr_t)&job;
            in.x[7] = k == HELPER_BEGINS ? j : k == SIGNALS ? (uint64_t)(uintptr_t)event : group;
            in.x[9] = group, in.x[12] = group, in.x[5] = group, in.x[10] = in.x[13] = in.x[6] = j;
            in.x[20] = (uint64_t)(uintptr_t)runs, in.x[22] = (uint64_t)(uintptr_t)g_target;
            if (way) in.x[1] = in.x[0];
            for (int half = 0; half < 2; half++) {
                memset(&g_groups_here[2], 0, 8), g_groups_here[2].of[0] = 5;
                out[half] = run(runs + seen[k] + place[k].at + half * SIZE / 2, in);
                if (k == WORKER_ENDS || k == HELPER_ENDS) assert(g_groups_here[2].of[0] == 4);
                for (int i = 16; i < 20; i++) out[half].x[i] = 0;
                if (k > HELPER_ENDS) out[half].x[30] = 0; // the processor's flags mean nothing at the other places
            }
            assert(!memcmp(&out[0], &out[1], sizeof out[0]));
            if (place[k].other) assert((out[0].x[11] == 123) == !way);
        }
    const uint32_t ended = g_threads[0].n; // the begins and ends of above
    assert(g_count == 1 && ended && g_threads[0].depth < DEPTH);
    g_threads[0].depth = 0, memset(&g_frame, 0, sizeof g_frame), memset(g_added, 0, sizeof g_added), memset(g_launched, 0, sizeof g_launched), g_ready = 0;

    frame();
    bg3_turns_frame();
    assert(g_frames == 1 && !g_ready && !g_lost);
    for (int i = 1; i < STEPS; i++) assert(g_steps[i] >= g_steps[i - 1]);
    assert(g_steps[0] >= 2 && g_steps[3] >= 4 && g_steps[STEPS - 1] >= 14);
    const Kind *s = of(runs_of[0]), *l = of(LAST_JOB), *o = of(runs_of[2]), *w = of(runs_of[4]); // the wrapped one by what it calls
    assert(s->group == SEEN_GROUP && s->level == 2 && l->group == LAST_GROUP && o->group == NO_GROUP && o->n == 1 && s->n == 1);
    assert(o->late >= 2 && w->late >= 4 && w->work >= 2 && o->work >= 2 && o->end - o->begin >= o->work + w->work - 0.001);
    assert(s->late >= 4 && l->late >= 2 && l->late < s->late && l->work < s->work); // the last was ready only when the group before it was done
    const Way *way = &g_ways[0]; // the last was ready when the other ended, and that when the drawing opened its group
    assert(g_last_seen[0].run == runs_of[0] && way->n == 1 && !g_ways[1].n && way->run[0] == LAST_JOB && way->run[1] == runs_of[2] && !way->run[2]);
    assert(way->ready[0] >= way->end[1] && way->begin[1] >= way->ready[1] + 2 && way->end[0] >= way->begin[0]);
    assert(g_busy[0] >= o->end - o->begin + s->end - s->begin - 0.001 && g_servers[0] == 0);
    tell();
    assert(!g_frames && !g_steps[0]);
    bg3_turns_frame(); // nothing new
    assert(!g_frames);
    // The other way gets reports of its own, after a few frames.
    g_views = g_first = 1;
    for (int i = 0; i < 20; i++) g_whole = (Frame){.signal = 1}, g_ready = 1, bg3_turns_frame();
    frame(), bg3_turns_frame();
    assert(g_frames == 1 && of(runs_of[2])->group == 0x158 && holds(0x158) && !holds(0x110) && !holds(NO_GROUP));
    tell();
    // A frame that the game doesn't draw this way doesn't count.
    at(SIGNALS, 7, NULL, 0, NULL, SIGNAL), at(WAITED, 0, NULL, 0, NULL, GOES_ON), bg3_turns_frame();
    assert(!g_frames);
    // Jobs that the server's thread adds.
    strcpy(g_threads[0].name, "ServerWorker");
    frame(), bg3_turns_frame();
    assert(g_servers[0] > 0 && g_servers[0] == g_busy[0] && of(runs_of[2])->server);
    // A whole frame with the last of a report, and only then.
    fflush(stderr);
    char path[] = "/tmp/turns_test.XXXXXX", line[256];
    const int file = mkstemp(path), was = dup(2);
    assert(file >= 0 && was >= 0 && dup2(file, 2) == 2);
    forget(), g_lines = EVERY / 3;
    frame(), bg3_turns_frame();
    assert(g_frames == 1);
    g_frames = EVERY / 3 - 1;
    frame(), bg3_turns_frame(), assert(g_frames == EVERY / 3); // the first of three in a report
    g_lines = EVERY / 15; // the closer way: neither before its turn nor after
    g_frames = 2 * EVERY / 15 - 2;
    frame(), bg3_turns_frame(), assert(g_frames == 2 * EVERY / 15 - 1);
    frame(), bg3_turns_frame(), assert(g_frames == 2 * EVERY / 15);
    frame(), bg3_turns_frame();
    g_lines = EVERY / 3;
    g_frames = EVERY - 1;
    frame(), bg3_turns_frame();
    fflush(stderr), dup2(was, 2);
    assert(!g_frames);
    FILE *r = fopen(path, "r");
    int heads = 0, jobs = 0, lasts = 0;
    while (fgets(line, sizeof line, r)) {
        double begin, end;
        char who[16], ready[24], by[16];
        unsigned long long run;
        unsigned group;
        int depth, queue;
        if (!strncmp(line, "[line] frame", 12)) heads++;
        else if (!strncmp(line, "[line]", 6)) {
            assert(sscanf(line, "[line] %15s %lf %lf %23s %d %llx %x %d %15s", who, &begin, &end, ready, &depth, &run, &group, &queue, by) == 9 && end > begin && !strcmp(who, "ServerWorker"));
            jobs++, lasts += run == LAST_JOB && end > 0;
        }
    }
    fclose(r), unlink(path);
    assert(heads == 3 && jobs >= 9 && lasts == 3);
    puts("ok");
}
