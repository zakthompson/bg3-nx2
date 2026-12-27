// GameThread going on with the next frame while the last is still being drawn: that the checks leave every register and the memory as the
// game's own instructions would, when it waits after all, and that it always has by the time it lets the next drawing start.
#include "../platform/os/os.h"
static unsigned long long g_test_now = 1000000000;
#define os_monotonic_ns() (g_test_now += 1000000)
// The group with what was seen: how many it still waits for, one of them until the last job closes it, and flags. A job of it is done whenever GameThread sleeps.
static unsigned g_seen[4] = {1, 3}, g_slept;
static unsigned g_beside[3][4]; // the groups with the scripts' garbage and the physics: each is done after so many sleeps ([2])
static void test_sleeps(void) { g_slept++; if (g_seen[0] > 1) g_seen[0]--; for (int i = 0; i < 3; i++) if (g_beside[i][2] && !--g_beside[i][2]) g_beside[i][1] |= 8; }
#define os_sleep_ns(ns) ((void)(ns), test_sleeps())
#include "../runtime/src/overlap.c"
#undef os_monotonic_ns
#undef os_sleep_ns
#include <assert.h>

volatile uint64_t bg3_played_from = 1;
uint64_t g_bg3_moved, bg3_turns_on[16];
void (*bg3_turns_begins)(uint64_t run);
static int g_off;
static unsigned char g_group[3][16];
static int g_readers = 2;
int bg3_view_readers(unsigned char *to[BG3_VIEW_READERS]) { to[0] = g_group[0], to[1] = g_group[1]; return g_readers; }
int bg3_ab_off(const char *name) { return !strcmp(name, g_off == 2 ? "helps" : "overlap") && g_off; }

enum { SIZE = 0x40000, LOOP_AT = 0, UPDATE_AT = 0x1000, SYSTEM_AT = 0x3000, WAITS_AT = 0x3400, GROUP_AT = 0x3500, LAST_AT = 0x3c00, DRAWS_AT = 0x4000, SYNC_AT = 0x6f00, EFFECTS_AT = 0x7000, QUEUE_AT = 0x7100, CALLS_AT = 0x7200, READERS_AT = 0x10000, PLAIN = 0x20000 };
typedef struct { uint64_t x[31], sp, v[32][2], guest[64]; } State; // sp: how far the thread's stack is from where it was
void go(const uint8_t *code, State *s);
__asm__(".text\n.p2align 4\n"
#ifdef __APPLE__
        "_go:\n"
#else
        "go:\n"
#endif
        "stp x29, x30, [sp, #-176]!\n stp x19, x20, [sp, #16]\n stp x21, x22, [sp, #32]\n stp x23, x24, [sp, #48]\n stp x25, x26, [sp, #64]\n stp x27, x28, [sp, #80]\n"
        "stp d8, d9, [sp, #96]\n stp d10, d11, [sp, #112]\n stp d12, d13, [sp, #128]\n stp d14, d15, [sp, #144]\n"
        "mov x21, x1\n mov x24, sp\n mov x27, x0\n add x19, x21, #256\n"
        "ldp q0, q1, [x19]\n ldp q2, q3, [x19, #32]\n ldp q4, q5, [x19, #64]\n ldp q6, q7, [x19, #96]\n"
        "ldp q8, q9, [x19, #128]\n ldp q10, q11, [x19, #160]\n ldp q12, q13, [x19, #192]\n ldp q14, q15, [x19, #224]\n"
        "ldp q16, q17, [x19, #256]\n ldp q18, q19, [x19, #288]\n ldp q20, q21, [x19, #320]\n ldp q22, q23, [x19, #352]\n"
        "ldp q24, q25, [x19, #384]\n ldp q26, q27, [x19, #416]\n ldp q28, q29, [x19, #448]\n ldp q30, q31, [x19, #480]\n"
        "ldr x20, [x21, #160]\n ldp x22, x23, [x21, #176]\n ldr x28, [x21, #224]\n"
        "ldp x0, x1, [x21]\n ldp x2, x3, [x21, #16]\n ldp x4, x5, [x21, #32]\n ldp x6, x7, [x21, #48]\n"
        "ldp x8, x9, [x21, #64]\n ldp x10, x11, [x21, #80]\n ldp x12, x13, [x21, #96]\n ldp x14, x15, [x21, #112]\n"
        "blr x27\n"
        "stp x0, x1, [x21]\n stp x2, x3, [x21, #16]\n stp x4, x5, [x21, #32]\n stp x6, x7, [x21, #48]\n"
        "stp x8, x9, [x21, #64]\n stp x10, x11, [x21, #80]\n stp x12, x13, [x21, #96]\n stp x14, x15, [x21, #112]\n stp x16, x17, [x21, #128]\n"
        "str x20, [x21, #160]\n str x22, [x21, #176]\n str x28, [x21, #224]\n mov x0, sp\n sub x0, x24, x0\n str x0, [x21, #248]\n mov sp, x24\n"
        "stp q0, q1, [x19]\n stp q2, q3, [x19, #32]\n stp q4, q5, [x19, #64]\n stp q6, q7, [x19, #96]\n"
        "stp q8, q9, [x19, #128]\n stp q10, q11, [x19, #160]\n stp q12, q13, [x19, #192]\n stp q14, q15, [x19, #224]\n"
        "stp q16, q17, [x19, #256]\n stp q18, q19, [x19, #288]\n stp q20, q21, [x19, #320]\n stp q22, q23, [x19, #352]\n"
        "stp q24, q25, [x19, #384]\n stp q26, q27, [x19, #416]\n stp q28, q29, [x19, #448]\n stp q30, q31, [x19, #480]\n"
        "ldp d8, d9, [sp, #96]\n ldp d10, d11, [sp, #112]\n ldp d12, d13, [sp, #128]\n ldp d14, d15, [sp, #144]\n"
        "ldp x19, x20, [sp, #16]\n ldp x21, x22, [sp, #32]\n ldp x23, x24, [sp, #48]\n ldp x25, x26, [sp, #64]\n ldp x27, x28, [sp, #80]\n ldp x29, x30, [sp], #176\n ret\n");
_Static_assert(__builtin_offsetof(State, v) == 256 && __builtin_offsetof(State, sp) == 248, "");


static uint8_t g_event_here[64], g_loop[64] __attribute__((aligned(16)));
static struct { uint64_t head[4]; const void *system; uint64_t more[3]; } g_node;
static struct { uint64_t head[3], run; } g_system;
static const uint64_t THIS = 0x142000010;
static uint64_t g_game[0x10000] __attribute__((aligned(16))); // of the game's memory, from where it keeps its groups to beyond the clock
static const uint64_t FIRST = 0x147d200b0;
#define GAME(at) g_game[((at) - FIRST) / 8]
static uint64_t g_pool = 0x1234;
uint64_t test_waited[4], test_first[64], test_clears = 1; // how often, and with which event, pool and number; the first value of each call; the 48 bytes with groups that it clears
// Stands in for the game's function that waits. It changes all it may, and more.
void test_waits(void);
#ifdef __APPLE__
#define GLOBAL(r, s) "adrp " r ", _" s "@PAGE\n add " r ", " r ", _" s "@PAGEOFF\n"
__asm__(".text\n.p2align 4\n_test_waits:\n"
#else
#define GLOBAL(r, s) "adrp " r ", " s "\n add " r ", " r ", :lo12:" s "\n"
__asm__(".text\n.p2align 4\ntest_waits:\n"
#endif
        GLOBAL("x9", "test_waited") "ldr x10, [x9]\n " GLOBAL("x12", "test_first") "str x7, [x12, x10, lsl #3]\n add x10, x10, #1\n str x10, [x9]\n str x6, [x9, #8]\n str x7, [x9, #16]\n"
        "add x11, x4, #8\n and x11, x11, #15\n lsl x11, x11, #32\n orr x11, x11, x2\n str x11, [x9, #24]\n" // the stack has to be even, not counting what was pushed
        GLOBAL("x13", "test_clears") "ldr x13, [x13]\n sub x13, x7, x13\n cmp x13, #48\n b.hs 1f\n str wzr, [x7, #4]\n 1:\n"
        "ldr x16, [x4], #8\n mov x17, #2\n mov x0, #1\n mov x1, #1\n mov x2, #1\n mov x3, #1\n mov x5, #1\n mov x6, #1\n mov x7, #1\n mov x8, #1\n mov x9, #1\n mov x10, #1\n mov x11, #1\n"
        "mov x12, #1\n mov x13, #1\n mov x14, #1\n mov x15, #1\n mov x22, #1\n mov x23, #1\n mov x25, #1\n mov x27, #1\n mov x28, #1\n"
        "movi v0.16b, #1\n movi v7.16b, #1\n movi v8.16b, #1\n movi v15.16b, #1\n movi v31.16b, #1\n ret\n");

static uint64_t g_literals[3], g_job_at[4], g_back, g_with; // where a function returns to and its argument, if not the usual
static State after(const uint8_t *code, int k) {
    static uint64_t guest[64];
    static State s;
    memset(&s, 0, sizeof s);
    for (int i = 0; i < 31; i++) s.x[i] = 0x1111111111111111ull * (uint64_t)(i % 15) + (uint64_t)i;
    for (int i = 0; i < 32; i++) s.v[i][0] = 77 + (uint64_t)i, s.v[i][1] = ~(uint64_t)i;
    memset(guest, 0x55, sizeof guest);
    s.x[3] = (uint64_t)(uintptr_t)g_loop, s.x[4] = (uint64_t)(uintptr_t)(guest + 33);
    if (k == SYSTEM) s.x[7] = (uint64_t)(uintptr_t)&g_node;
    if (k >= SYNC) s.x[7] = g_with ? g_with : (uint64_t)(uintptr_t)g_loop;
    if (g_back) guest[33] = g_back;
    if (k == LAST) s.x[7] = (uint64_t)(uintptr_t)g_job_at + 0x10;
    if (k == OPENED) guest[33 + 0x78 / 8] = (uint64_t)(uintptr_t)g_job_at;
    s.x[22] = s.x[28] = 0; // these are free at all places
    s.x[23] = 0;
    go(code, &s);
    s.x[22] = k == LOOP ? s.x[22] & 0xffffffff : 0, s.x[28] = k == SYSTEM || k == SIGNAL || k >= LAST ? 0 : s.x[28], s.x[16] = k == SYSTEM || k == LAST || k >= SYNC ? s.x[16] : 0, s.x[17] = k == SYSTEM || k >= LAST ? s.x[17] : 0;
    memset(guest, 0, (k == WAIT || k == LOOP ? 33 : k == SIGNAL ? 32 : 27) * 8); // below the stack anything may be
    memcpy(s.guest, guest, sizeof guest);
    return s;
}
static uint32_t to(uint32_t from, uint32_t at) { return 0x14000000 | (((at - from) / 4) & 0x3ffffff); } // b

int main(void) {
    OsCode place_;
    assert(!os_code_alloc(&place_, SIZE));
    uint8_t *const code = place_.rw, *const runs_at = (uint8_t *)(uintptr_t)place_.exec;
    enum { FUNCTIONS = 12 + READERS };
    static uint8_t meta[HEADER + FUNCTIONS * sizeof(Fn)], before[SIZE];
    Fn fns[FUNCTIONS] = {{LOOPS, LOOP_AT, 0}, {UPDATE, UPDATE_AT, 0}, {place[SYSTEM].fn, SYSTEM_AT, 0}, {WAITS, WAITS_AT, 0}, {LAST_JOB, LAST_AT, 0}, {DRAWS, DRAWS_AT, 0}, {WAITS_GROUP, GROUP_AT, 0}, {place[EFFECTS].fn, EFFECTS_AT, 0}, {place[QUEUE].fn, QUEUE_AT, 0}, {place[SYNC].fn, SYNC_AT, 0}, {place[CALLS_LEFT].fn, CALLS_AT, 0}, {BEGINS, GROUP_AT, 0}};
    for (int i = 0; i < READERS; i++) fns[12 + i] = (Fn){reader[i].fn, READERS_AT, 0};
    static const uint32_t begins[PLACES] = {[LOOP] = LOOP_AT, [SIGNAL] = LOOP_AT, [WAIT] = LOOP_AT, [SYSTEM] = SYSTEM_AT, [LAST] = LAST_AT, [OPENED] = DRAWS_AT, [SYNC] = SYNC_AT, [EFFECTS] = EFFECTS_AT, [QUEUE] = QUEUE_AT, [CALLS_LEFT] = CALLS_AT};
    memcpy(meta + HEADER, fns, sizeof fns);
    const uint32_t back = 0xd61f0340 /* br x26 */, keeps = 0xaa1e03fa /* mov x26, x30 */;
    const uint32_t body[] = {0xd2800f6b /* mov x11, #123 */, 0xd28009b0 /* mov x16, #77 */, 0xd2800051 /* mov x17, #2 */, 0xa8c17bfd /* ldp x29, x30, [sp], #16 */, 0xd65f03c0 /* ret */};
    const uint32_t jump[2] = {0x58000050, 0xd61f0200};
    const uint64_t waits = (uint64_t)(uintptr_t)test_waits;
    g_literals[0] = 0x777, g_literals[1] = 0x142d1b66f, g_literals[2] = (uint64_t)(uintptr_t)&g_pool;
    enum { ENTRIES = 0x3800 }; // of each place, 16 bytes apart: keeps the way back
    for (uint32_t half = 0; half < SIZE; half += PLAIN) { // the second stays as it is
        uint8_t *c = code + half;
        for (int k = 0; k < PLACES; k++) {
            const uint32_t at = begins[k] + place[k].at, entry[2] = {keeps, to(ENTRIES + 16 * (uint32_t)k + 4, at)};
            memcpy(c + at, place[k].is, 16);
            if (k == SYSTEM || k == LAST || k >= SYNC) memcpy(c + at + 16, body, sizeof body);
            else memcpy(c + at + 16, &back, 4);
            const uint32_t equal = 0x9a9f17eb /* cset x11, eq */;
            if (k == EFFECTS) memcpy(c + at + 16, &equal, 4); // the game's code goes on with a branch on the last comparison
            memcpy(c + ENTRIES + 16 * k, entry, 8);
        }
        const uint32_t ends[2] = {0xd2800fcb /* mov x11, #126 */, back};
        memcpy(c + 0x208, ends, 8);
        for (int i = 0; i < 3; i++) memcpy(c + literal[i], &g_literals[i], 8);
        memcpy(c + UPDATE_AT + ISNT, &ISNT_IS, 4);
        for (int i = 0; i < READERS; i++) { const uint64_t clock = CLOCK + reader[i].is; memcpy(c + READERS_AT + reader[i].at, &clock, 8); }
        memcpy(c + WAITS_AT, jump, 8), memcpy(c + WAITS_AT + 8, &waits, 8), memcpy(c + GROUP_AT, c + WAITS_AT, 16);
    }
    memcpy(before, code, SIZE);
#define CODE(n) bg3_overlap_code(meta, n, code, SIZE, (uint64_t)(uintptr_t)runs_at)
    assert(!CODE(FUNCTIONS) && !memcmp(before, code, SIZE)); // nobody asked for it
    setenv("BG3_OVERLAP", "0", 1), assert(!CODE(FUNCTIONS) && !memcmp(before, code, SIZE));
    setenv("BG3_OVERLAP", "3", 1), setenv("BG3_OVERLAP_UNTIL", "142000010,0", 1);
    for (int k = 0; k < PLACES + 1; k++) { // something else is there
        uint8_t *p = code + (k == PLACES ? UPDATE_AT + ISNT : begins[k] + place[k].at + 12);
        *p ^= 1, assert(!CODE(FUNCTIONS)), *p ^= 1;
        assert(!memcmp(before, code, SIZE));
    }
    code[READERS_AT + reader[2].at] ^= 8, assert(!CODE(FUNCTIONS)), code[READERS_AT + reader[2].at] ^= 8;
    assert(!CODE(6) && !CODE(FUNCTIONS - 1) && !memcmp(before, code, SIZE)); // one is missing
    assert(CODE(FUNCTIONS));
    uint32_t always;
    memcpy(&always, code + UPDATE_AT + ISNT, 4), assert(always == to(ISNT, CALLS));
    for (int i = 0; i < READERS; i++) { const uint8_t *copy; memcpy(&copy, code + READERS_AT + reader[i].at, 8), assert(copy == g_clock + reader[i].is); }
    assert(!memcmp(before + PLAIN, code + PLAIN, SIZE - PLAIN) && !os_code_seal(&place_));

    static const uint64_t besides[3] = {0x147d200b0, 0x147d200b8, 0x147d200d0};
    g_bg3_moved = (uint64_t)(uintptr_t)g_game - FIRST;
    GAME(0x147d200c0) = (uint64_t)(uintptr_t)g_group[2], GAME(0x147d200c8) = 0x5678, GAME(SEEN) = (uint64_t)(uintptr_t)g_seen;
    for (int i = 0; i < 3; i++) GAME(besides[i]) = (uint64_t)(uintptr_t)g_beside[i];
    uint64_t *const clock = (uint64_t *)(uintptr_t)(CLOCK + g_bg3_moved);
    g_runs_held[HOLDS_SYNC] = g_runs_held[HOLDS_EFFECTS] = g_runs_held[HOLDS_QUEUE] = g_runs_held[HOLDS_CALLS] = waits;
    g_node.system = &g_system, g_system.run = THIS + g_bg3_moved, g_ways = LATER;
    const void *event = g_event_here;
    memcpy(g_loop + 0x28, &event, 8);
#define PLAIN_(k) after(runs_at + PLAIN + ENTRIES + 16 * (k), k)
#define MINE(k) after(runs_at + ENTRIES + 16 * (k), k)
#define SAME(k) ({ const State a = PLAIN_(k), b = MINE(k); assert(!memcmp(&a, &b, sizeof a)); })
    // Without anything to wait for, it does what the game does.
    SAME(LOOP);
    g_loop[0xc] = 1, SAME(LOOP), assert(MINE(LOOP).x[11] == 126), g_loop[0xc] = 0;
    SAME(SIGNAL), assert(MINE(SIGNAL).x[7] == (uint64_t)(uintptr_t)g_event_here + 24);
    SAME(WAIT), assert(MINE(WAIT).x[7] == 0x1234 && MINE(WAIT).x[6] == (uint64_t)(uintptr_t)g_event_here);
    assert(!test_waited[0]);
    SAME(SYSTEM), assert(g_met); // the system was in this frame, so the next may go on early

    // Now it goes on without waiting, as if it had: to the loop's start.
#define CALLED(...) ({ const uint64_t is[] = {__VA_ARGS__}; assert(test_waited[0] == sizeof is / 8 && !memcmp(is, test_first, sizeof is)); test_waited[0] = 0; })
#define GOES_ON_EARLY_NOW() ({ const State a = PLAIN_(LOOP), b = MINE(WAIT); assert(!memcmp(&a, &b, sizeof a) && g_event && !g_met); })
#define GOES_ON_EARLY() ({ SAME(OPENED); GOES_ON_EARLY_NOW(); })
    GOES_ON_EARLY();
    SAME(LOOP), assert(!test_waited[0]);
    // But never before the jobs that tidy up in the scripts and step the physics are done: no update may meet them.
#define BESIDE(i, n) (g_beside[i][1] = 7, g_beside[i][2] = (n))
#define IS(i) (uint64_t)(uintptr_t)g_beside[i]
#define ALONE() assert(g_beside[0][1] == 15 && g_beside[1][1] == 15 && g_beside[2][1] == 15), memset(g_beside, 0, sizeof g_beside)
    SAME(SYSTEM), test_waited[0] = 0, SAME(SIGNAL), BESIDE(0, 5), BESIDE(1, 2), BESIDE(2, 3), GOES_ON_EARLY(), ALONE(), CALLED(IS(0), IS(1), IS(2)); // and cleared by the game's function
    BESIDE(1, 1), g_beside[1][1] = 15, g_beside[1][2] = 0, SAME(SYSTEM), CALLED(0x1234), SAME(SIGNAL), GOES_ON_EARLY(), CALLED(IS(1)), memset(g_beside, 0, sizeof g_beside); // done, but not cleared
    g_node.system = NULL, SAME(SYSTEM), g_node.system = &g_system; // the first of the graph has none
    g_system.run++, SAME(SYSTEM), g_system.run--, assert(!test_waited[0]); // another system
    SAME(SYSTEM); // this one waits before it begins, and nothing else changes
    assert(test_waited[0] == 1 && test_waited[1] == (uint64_t)(uintptr_t)g_event_here + 12 && test_waited[2] == 0x1234 && test_waited[3] == 2 && !g_event);
    SAME(SYSTEM), SAME(SIGNAL), assert(test_waited[0] == 1); // once is enough

    // The clock of the drawing is the one before the signal.
    clock[1] = 5, SAME(SIGNAL), clock[1] = 6, assert(g_clock[8] == 5);

    // What touches the lamps and particles has to wait too, and what was left for GameThread until its next signal.
#define HOLDS_BACK(k) ({ const State b = MINE(k), a = PLAIN_(OPENED); assert(b.x[17] == 0 && b.x[16] == b.guest[33] && b.x[4] == a.x[4] + 8 && b.x[7] == with && b.x[11] == 0x1111111111111111ull * 11 + 11); })
    const uint64_t with = (uint64_t)(uintptr_t)g_loop, moves = 0x5678;
    // Of the sync it does the first wait, for the animations, in its place: called as the game would, and back to where the sync goes.
#define ONLY_WAITS() ({ const State b = MINE(SYNC), a = PLAIN_(OPENED); assert(b.x[17] == 2 && b.x[16] == b.guest[33] && b.x[4] == a.x[4] + 8 && test_waited[1] == 1); })
    test_waited[0] = 0, SAME(SYNC), SAME(EFFECTS), SAME(QUEUE), SAME(CALLS_LEFT), SAME(SYSTEM), SAME(SIGNAL), CALLED();
    GOES_ON_EARLY(), HOLDS_BACK(EFFECTS), HOLDS_BACK(QUEUE), SAME(SYSTEM), CALLED(0x1234, with), SAME(EFFECTS), SAME(QUEUE), SAME(SYSTEM), CALLED();
    SAME(SIGNAL), CALLED(with), SAME(SIGNAL), CALLED();
    SAME(SYSTEM), GOES_ON_EARLY(), ONLY_WAITS(), HOLDS_BACK(EFFECTS), HOLDS_BACK(QUEUE), CALLED(moves), SAME(SYSTEM), CALLED(0x1234, with, with), SAME(SYNC), SAME(SIGNAL), CALLED(with);
    GOES_ON_EARLY(), HOLDS_BACK(QUEUE), HOLDS_BACK(EFFECTS), SAME(SIGNAL), CALLED(0x1234, with, with); // the system doesn't come
    g_loop[48] = 0, SAME(EFFECTS), assert(MINE(EFFECTS).x[11] == 1), g_loop[48] = 1, SAME(EFFECTS), assert(MINE(EFFECTS).x[11] == 0), g_loop[48] = 0; // the flags are right too
    // The queue at the start of the loop, but only that call of the function; and nothing is lost if one of them comes more than once.
#define WITH(w, k) ({ const uint64_t was = with; g_with = (w); { const uint64_t with = g_with; HOLDS_BACK(k); } g_with = 0, (void)was; })
    SAME(SYSTEM), GOES_ON_EARLY(), SAME(CALLS_LEFT), CALLED();
    g_back = LOOPS_CALL + g_bg3_moved, HOLDS_BACK(CALLS_LEFT), g_back = 0;
    WITH(0x501, EFFECTS), WITH(0x502, QUEUE), WITH(0x503, EFFECTS), WITH(0x504, QUEUE), assert(g_sum.again == 2);
    SAME(SYSTEM), CALLED(0x1234, 0x501, 0x503), assert(g_holds == 5), SAME(SIGNAL), CALLED(with, 0x502, 0x504), assert(!g_holds && !g_done);
    SAME(SYSTEM), GOES_ON_EARLY();
    for (uint64_t i = 0; i < MANY; i++) WITH(0x600 + i, EFFECTS);
    g_taken = 1, SAME(EFFECTS), assert(g_sum.full == 1); // no room: it runs, once the drawing is through
    SAME(SYSTEM), assert(test_waited[0] == 1 + MANY && test_first[1] == 0x600 && test_first[MANY] == 0x600 + MANY - 1 && !g_holds), test_waited[0] = 0, SAME(SIGNAL), CALLED();
    SAME(SYSTEM), GOES_ON_EARLY(), HOLDS_BACK(EFFECTS), g_system.run = ADDS_EFFECTS + g_bg3_moved, SAME(SYSTEM), CALLED(0x1234, with), SAME(SYSTEM), CALLED(); // the one that adds the next effects does
    g_system.run = THIS + g_bg3_moved, SAME(SYSTEM), CALLED(), SAME(SIGNAL), CALLED();
    test_waited[0] = 1, g_sum.early = 1, g_sum.late = 0;

    // The system doesn't come: it waits before the next signal, and doesn't go on early after a frame without it.
    GOES_ON_EARLY(), SAME(SIGNAL), assert(test_waited[0] == 2 && test_waited[1] == (uint64_t)(uintptr_t)g_event_here + 12);
    assert(!g_met), SAME(WAIT), assert(!g_event);

    // When it may not.
    SAME(SYSTEM), g_opened = 0, SAME(WAIT), assert(!g_event); // the drawing hasn't got that far within a while
    SAME(SYSTEM), g_off = 1, SAME(WAIT), assert(!g_event), g_off = 0;
    SAME(SYSTEM), bg3_played_from = 0, SAME(WAIT), assert(!g_event), bg3_played_from = 1;
    SAME(SYSTEM), g_loop[0xc] = 1, SAME(WAIT), assert(!g_event), g_loop[0xc] = 0;
    assert(test_waited[0] == 2 && g_sum.early == 2 && g_sum.late == 1);

    // Waiting only for what reads the level: the last job tells how it is called, then GameThread does it instead, once.
    const uint64_t job = (uint64_t)(uintptr_t)g_job_at + 0x10, last = (uint64_t)(uintptr_t)g_group[2];
#define DRAWN() ({ SAME(OPENED); assert(g_opened && g_job == job); SAME(LAST); assert(g_taken == 1); })
#define SKIPS_LAST() ({ const State b = MINE(LAST), a = PLAIN_(OPENED); assert(b.x[17] == 0 && b.x[16] == b.guest[33] && b.x[4] == a.x[4] + 8 && b.x[7] == job && b.x[11] == 0x1111111111111111ull * 11 + 11); })
    g_ways = SOONER, test_waited[0] = 0;
    SAME(SIGNAL), assert(!g_as_known), SAME(WAIT), assert(!g_event);
    DRAWN(), SAME(LOOP), CALLED();
    SAME(SIGNAL), assert(g_as_known && !g_opened && !g_taken && !g_job), CALLED(); // the drawing has to be through before the next
    SAME(OPENED);
    { const State a = PLAIN_(LOOP), b = MINE(WAIT); assert(!memcmp(&a, &b, sizeof a) && !g_event && g_taken == 3); } // goes on at the loop's start
    CALLED(0x1234);
    SKIPS_LAST(), SAME(SIGNAL), CALLED(), assert(g_as_known && !g_taken);
    // The last job waits for that group and does other jobs meanwhile, and one of those could be itself. So nothing may be left in it by then.
    SAME(OPENED), g_seen[0] = 4, g_slept = 0, (void)MINE(WAIT), CALLED(0x1234), assert(g_taken == 3 && g_seen[0] == 1 && g_slept == 3);
    SKIPS_LAST(), SAME(SIGNAL), CALLED(), assert(g_as_known);
    SAME(OPENED), g_seen[0] = 4, g_seen[1] = 7, g_slept = 0, (void)MINE(WAIT), CALLED(0x1234), assert(!g_slept), g_seen[0] = 1, g_seen[1] = 3; // closed: that job has begun
    SKIPS_LAST(), SAME(SIGNAL), CALLED(), assert(g_as_known);
    // If it still comes to itself in there, it isn't done twice.
    t_last = 1, g_taken = 2, SAME(LAST), assert(!g_sum.nested), SKIPS_LAST(), assert(g_sum.nested == 1 && g_taken == 2), t_last = g_taken = 0, g_ran = 0;
    // The drawing was quicker: the last job is on its way already, so this only waits for it.
    DRAWN(), (void)MINE(WAIT), CALLED(0x1234), assert(g_taken == 1), SAME(SIGNAL), CALLED(), assert(g_as_known);
    // The groups aren't as expected, the job was another one, or the drawing has opened nothing: as the game does it.
    g_readers = 0, SAME(OPENED), (void)MINE(WAIT), CALLED(0x1234), assert(!g_taken), g_readers = 2;
    SAME(LAST), g_ran++, SAME(SIGNAL), CALLED(), assert(!g_as_known), DRAWN(), SAME(WAIT), assert(!g_event && !test_waited[0]);
    SAME(SIGNAL), CALLED(), assert(g_as_known), (void)MINE(WAIT), CALLED(0x1234), SAME(LAST), SAME(SIGNAL), CALLED();
    assert(!g_as_known);

    // Both: at once, then before the system.
    g_ways = LATER | SOONER;
    DRAWN(), SAME(SYSTEM), SAME(SIGNAL), CALLED(), assert(g_as_known);
    GOES_ON_EARLY(), SAME(LOOP), CALLED(), SAME(SYSTEM), CALLED(0x1234), assert(g_taken == 3);
    SKIPS_LAST(), SAME(SIGNAL), CALLED();
    // ... and without the system in the frame before, at the loop's end.
    g_met = 0, SAME(OPENED), (void)MINE(WAIT), CALLED(0x1234), assert(!g_event && g_taken == 3);
    SKIPS_LAST(), SAME(SIGNAL), CALLED(), assert(!g_through);

    // The second system: there it waits for all of the drawing, also for what it still owes; and then not again before the signal.
    g_until[1] = THIS + 1;
#define SECOND() ({ g_system.run++; SAME(SYSTEM); g_system.run--; })
    DRAWN(), SAME(SYSTEM), SAME(SIGNAL), CALLED(), assert(g_as_known);
    GOES_ON_EARLY(), SAME(LOOP), SAME(SYSTEM), CALLED(0x1234), SECOND(), CALLED(), assert(g_through);
    SECOND(), SKIPS_LAST(), SAME(SIGNAL), CALLED(), assert(g_as_known && !g_through && g_met);
    GOES_ON_EARLY(), SECOND(), CALLED(0x1234), SAME(SYSTEM), SKIPS_LAST(), SAME(SIGNAL), CALLED();
    GOES_ON_EARLY(), HOLDS_BACK(EFFECTS), SAME(SYSTEM), CALLED(0x1234), SECOND(), CALLED(with), SKIPS_LAST(), SAME(SIGNAL), CALLED(); // the effects only after all of the drawing

    // The animations early: at the loop's start for what reads the level, with the last job; before the system for the rest.
    static uint64_t anim[BEFORE / 8 + 2];
    uint32_t *const flags = (uint32_t *)(void *)anim + 1;
    const uint64_t group = (uint64_t)(uintptr_t)anim;
    anim[BEFORE / 8] = last, *flags = 1;
    GAME(0x147d200c8) = group, g_until[1] = 0, g_ways = LATER | ANIMATED;
    GOES_ON_EARLY(), CALLED(group), assert(g_event && g_taken == 3 && g_sum.animated == 1 && anim[BEFORE / 8] == last);
    ONLY_WAITS(), HOLDS_BACK(EFFECTS), SKIPS_LAST(), CALLED(group), SAME(SYSTEM), CALLED(0x1234, with, with), assert(!g_event && g_through && !g_drawing);
    SAME(SIGNAL), CALLED(), assert(g_as_known);
    BESIDE(0, 9), BESIDE(1, 1), BESIDE(2, 2), GOES_ON_EARLY(), ALONE(), CALLED(group, IS(0), IS(1), IS(2)), SKIPS_LAST(), SAME(SYSTEM), CALLED(0x1234), SAME(SIGNAL), CALLED(), assert(g_as_known); // after the animations have begun
    GOES_ON_EARLY(), CALLED(group), SKIPS_LAST(), SAME(SIGNAL), CALLED(0x1234), assert(g_as_known && !g_met); // the system doesn't come
    DRAWN(), SAME(SYSTEM), SAME(SIGNAL), CALLED();
    // The drawing was quicker: the last job may still be at work, so the animations wait for its group.
    DRAWN(), (void)MINE(WAIT), CALLED(group), assert(g_event), SAME(SYSTEM), CALLED(0x1234), SAME(SIGNAL), CALLED();
    // The views aren't as expected: all of the drawing first. The last job was another one: it doesn't go on early at all.
    g_readers = 0, SAME(OPENED), (void)MINE(WAIT), CALLED(0x1234), assert(!g_event && !g_drawing && g_sum.animated == 4), g_readers = 2;
    SAME(LAST), SAME(SYSTEM), g_ran++, SAME(SIGNAL), CALLED(), assert(!g_as_known), DRAWN(), SAME(WAIT), assert(!g_event), SAME(SIGNAL), CALLED();
    // It helps while it isn't known yet what is seen: those groups come first, by the game's function alone, and then not again.
    g_ways |= HELPS, DRAWN(), SAME(SYSTEM), SAME(SIGNAL), CALLED(), assert(g_as_known);
    test_clears = (uint64_t)(uintptr_t)g_beside;
    BESIDE(0, 9), BESIDE(2, 2), g_slept = 0, GOES_ON_EARLY(), CALLED(IS(0), IS(2), group), assert(!g_slept && g_sum.helped == 2), SKIPS_LAST(), SAME(SYSTEM), CALLED(0x1234), SAME(SIGNAL), CALLED();
    // Off in its turn: as without it.
    g_off = 2, BESIDE(0, 9), BESIDE(1, 1), g_slept = 0, GOES_ON_EARLY(), CALLED(group, IS(0), IS(1)), assert(g_slept == 9 && g_sum.helped == 2), SKIPS_LAST(), SAME(SYSTEM), CALLED(0x1234), SAME(SIGNAL), CALLED(), g_off = 0;
    g_ways &= ~HELPS, test_clears = 1, memset(g_beside, 0, sizeof g_beside);
    // And on past the system: there it only takes back the event, and all of the drawing, with what was held back, comes before the second one.
    g_ways = LATER | SOONER | ANIMATED, g_until[1] = THIS + 1;
    DRAWN(), SAME(SYSTEM), SAME(SIGNAL), CALLED(), assert(g_as_known);
    GOES_ON_EARLY(), CALLED(group), HOLDS_BACK(EFFECTS), SAME(SYSTEM), CALLED(0x1234), assert(!g_event && g_drawing && !g_through);
    SECOND(), CALLED(with), assert(g_through && !g_drawing), SKIPS_LAST(), SAME(SIGNAL), CALLED(), assert(g_as_known && g_met);
    g_ways = LATER | ANIMATED, g_until[1] = 0;
    // Only a group that is in use, hasn't begun, and has the last job's before it and nothing else.
    for (int k = 0; k < 3; k++) {
        *flags = k == 0 ? 3 : 1, anim[BEFORE / 8] = k == 1 ? last + 8 : last, anim[BEFORE / 8 + 1] = k == 2 ? last : 0;
        DRAWN(), SAME(SYSTEM), SAME(SIGNAL), CALLED(), GOES_ON_EARLY(), CALLED(), SAME(SYSTEM), CALLED(0x1234), SKIPS_LAST(), SAME(SIGNAL), CALLED();
    }
    printf("ok: waits later, once, and with every register as before\n");
    return 0;
}
