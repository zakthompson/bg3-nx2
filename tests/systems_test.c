// The measurement of the systems that GameThread's part of a frame waits for: that the checks leave every register and the memory as
// the game's own instructions would, and what comes out for a small graph whose times are known.
#include "../platform/os/os.h"
static _Atomic unsigned long long g_now = 1000000000; // what the measurement takes for the time, so that a busy computer changes nothing
static unsigned long long test_clock(void) { return g_now; }
#define os_monotonic_ns test_clock
#include "../runtime/src/systems.c"
#undef os_monotonic_ns
#include <assert.h>
#include <math.h>
#include <pthread.h>
#include <unistd.h>

volatile uint64_t bg3_played_from = 1;
uint64_t g_bg3_moved;
static int g_kept_for;
void bg3_profile_keep(void) { __atomic_fetch_add(&g_kept_for, 1, __ATOMIC_RELAXED); }

// ---- the checks
enum { SIZE = 0x20000, PAGE = 0x2000 };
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

static uint8_t g_level[0x400] __attribute__((aligned(16))), g_level_node[64] __attribute__((aligned(16)));
static uint32_t g_way;
static State after(const uint8_t *code, int k, int uneven) {
    static uint64_t guest[64];
    static State s;
    for (int i = 0; i < 31; i++) s.x[i] = 0x1111111111111111ull * (uint64_t)(i % 15) + (uint64_t)i;
    for (int i = 0; i < 32; i++) s.v[i][0] = 77 + (uint64_t)i, s.v[i][1] = ~(uint64_t)i;
    memset(guest, 0x55, sizeof guest);
    s.x[4] = (uint64_t)(uintptr_t)(guest + 32), s.x[7] = (uint64_t)(uintptr_t)(k == SYSTEM ? g_level_node : g_level) + (uint64_t)uneven;
    if (k == JOB) s.x[20] = (uint64_t)(uintptr_t)(code + 4 - place[JOB].at), s.x[22] = (uint64_t)(uintptr_t)&g_way, s.x[23] = 0x142000000;
    go(code, &s);
    if (k == JOB) s.x[20] = 0;
    memcpy(s.guest, guest, sizeof guest);
    return s;
}

// ---- a graph:   0 > 1 > 3   1: 30 ms, on the other thread; 2: 10 ms, only GameThread; 3: 20 ms, only GameThread, 5 of them wait;
//                     > 2 > 3 + 4  4: 1 ms, within that wait. 5: of another level, 5 ms, done by GameThread when it has nothing else to do
typedef struct { uint64_t head[2]; const void *const *next; uint32_t none, many; const void *system; const void *world; uint32_t left, start; } GameNode;
typedef struct { uint64_t none[4]; const uint32_t *keys; uint32_t none2, many; } GameSet;
typedef struct { uint64_t object; uint32_t index, index2; uint8_t alone, any, on, f3[5]; uint64_t run, none[3]; GameSet before, uses, reads, writes; } GameSystem;
_Static_assert(__builtin_offsetof(GameNode, next) == 0x10 && __builtin_offsetof(GameNode, many) == 0x1c && __builtin_offsetof(GameNode, system) == 0x20 && __builtin_offsetof(GameNode, world) == 0x28, "");
_Static_assert(__builtin_offsetof(GameSystem, any) == 0x11 && __builtin_offsetof(GameSystem, run) == 0x18 && __builtin_offsetof(GameSystem, before) == BEFORE_IT && __builtin_offsetof(GameSystem, reads) == READS && __builtin_offsetof(GameSystem, writes) == WRITES && sizeof(GameSystem) == 0xf8, "");
static uint8_t g_world[0x400] __attribute__((aligned(16))), g_other[0x400] __attribute__((aligned(16)));
static GameSystem g_system[6];
static GameNode g_node[6];
static const void *g_next0[] = {&g_node[1], &g_node[2]}, *g_next1[] = {&g_node[3]}, *g_next2[] = {&g_node[3], &g_node[4]};
static _Atomic int g_go, g_began, g_end, g_done;
static void sleep_ms(uint64_t n) { g_now += n * 1000000; }
static void runs(int i, uint64_t n) { bg3_systems_begins(SYSTEM, &g_node[i]), sleep_ms(n), bg3_systems_ends(SYSTEM); }
static void *other(void *none) {
    for (int f = 1; f <= 3; f++) {
        while (g_go < f) os_sleep_ns(10000);
        bg3_systems_begins(SYSTEM, &g_node[1]), g_began = f;
        while (g_end < f) os_sleep_ns(10000);
        bg3_systems_ends(SYSTEM), g_done = f;
    }
    return none;
}
static void frame(int f) {
    bg3_systems_begins(MAIN, NULL), bg3_systems_begins(STEP, NULL);
    bg3_systems_begins(BEFORE, NULL), sleep_ms(2), bg3_systems_ends(BEFORE);
    bg3_systems_begins(UPDATE, g_world);
    runs(0, 1), g_go = f;
    while (g_began < f) os_sleep_ns(10000);
    runs(2, 10);
    bg3_systems_begins(JOB, NULL), runs(5, 5), bg3_systems_ends(JOB);
    bg3_systems_begins(JOB, NULL), sleep_ms(3), bg3_systems_ends(JOB);
    sleep_ms(12), g_end = f; // it has nothing to do
    while (g_done < f) os_sleep_ns(10000);
    bg3_systems_begins(SYSTEM, &g_node[3]), sleep_ms(15);
    bg3_systems_begins(WAITS, NULL), sleep_ms(3), bg3_systems_begins(WAITS, NULL), sleep_ms(2), bg3_systems_ends(WAITS), runs(4, 1), bg3_systems_ends(WAITS);
    bg3_systems_ends(SYSTEM);
    bg3_systems_begins(CHANGES, g_world), sleep_ms(4), bg3_systems_ends(CHANGES);
    bg3_systems_ends(UPDATE), bg3_systems_ends(STEP), sleep_ms(1), assert(!g_ready), bg3_systems_ends(MAIN), assert(g_ready);
}
static int near(double is, double should) { return fabs(is - should) < 1e-6; }

int main(void) {
    OsCode place_;
    assert(!os_code_alloc(&place_, SIZE));
    uint8_t *const code = place_.rw, *const runs_at = (uint8_t *)(uintptr_t)place_.exec;
    static uint8_t meta[HEADER + PLACES * sizeof(Fn)], before[SIZE];
    // What follows each place: it changes a few registers, says how it ended in x16 and x17, and returns. JOB keeps the way back in x26.
    const uint32_t body[] = {0xd2800f6b /* mov x11, #123 */, 0x4e080d63 /* dup v3.2d, x11 */, 0xd28009b0 /* mov x16, #77 */, 0xd2800051 /* mov x17, #2 */, 0xa8c17bfd /* ldp x29, x30, [sp], #16 */, 0xd65f03c0 /* ret */};
    const uint32_t other_way[] = {0xd2800fcb /* mov x11, #126 */, 0xd2800010 /* mov x16, #0 */, 0xd2800011 /* mov x17, #0 */, 0xa8c17bfd, 0xd65f03c0};
    const uint32_t called[] = {0xd2800f8b /* mov x11, #124 */, 0xd28009d0 /* mov x16, #78 */, 0xd2800031 /* mov x17, #1 */, 0xd65f03c0}, end = 0xd61f0340 /* br x26 */, start = 0xaa1e03fa /* mov x26, x30 */;
    static uint64_t loaded = 0x12345678;
    const uint64_t loads = (uint64_t)(uintptr_t)&loaded;
    uint32_t page[PLACES];
    int fns = 0;
    for (int half = 0; half < 2; half++) { // the second one stays without checks; WAITS and the two with branches need the largest
        uint32_t at = (uint32_t)half * SIZE / 2;
        for (int k = 0; k < PLACES; k++) {
            if (k == JOB) { page[k] = page[UPDATE]; }
            else {
                if (!half) memcpy(meta + HEADER + fns++ * sizeof(Fn), &(Fn){place[k].fn, at, 0}, sizeof(Fn));
                page[k] = at, at += k == UPDATE || k == WAITS ? PAGE : 0x400;
            }
            uint8_t *p = code + page[k] + place[k].at;
            memcpy(p, place[k].is, 16);
            if (k != JOB) memcpy(p + 16, body, sizeof body);
            else memcpy(p - 4, &start, 4), memcpy(p + 16, &end, 4);
            if (k == MAIN) memcpy(code + page[k] + LITERAL, &loads, 8);
            if (k == WAITS) memcpy(code + page[k] + UNEVEN, other_way, sizeof other_way);
        }
        if (!half) {
            memcpy(meta + HEADER + fns++ * sizeof(Fn), &(Fn){branch[1].fn, at, 0}, sizeof(Fn));
            memcpy(code + at + branch[1].at, branch[1].is, 12), memcpy(code + page[UPDATE] + branch[0].at, branch[0].is, 12);
            at += 0x1000, assert(at <= SIZE / 2 - 0x100);
        }
        g_way = 0x1800, memcpy(code + page[UPDATE] + g_way, called, sizeof called);
    }
    const uint32_t *worker = (const uint32_t *)(const void *)(code + ((const Fn *)(const void *)(meta + HEADER))[fns - 1].off + 0x3a0);
    memcpy(before, code, SIZE);
#define CODE() bg3_systems_code(meta, (uint32_t)fns, code, SIZE, (uint64_t)(uintptr_t)runs_at)
    assert(!CODE() && !memcmp(before, code, SIZE)); // nobody asked for it
    bg3_systems_frame();
    setenv("BG3_SYSTEMS", "1", 1), setenv("BG3_TURNS", "1", 1), setenv("BG3_SYSTEMS_SLOW", "40", 1);
    setenv("BG3_PROFILE_LONG", "15:142000020,25:142000010", 1); // the first takes 10 ms, the second 30
    assert(!CODE() && !memcmp(before, code, SIZE));
    unsetenv("BG3_TURNS");
    for (int k = 0; k < PLACES + BRANCHES; k++) { // something else is there
        uint8_t *p = k < PLACES ? code + ((const Fn *)(const void *)(meta + HEADER))[k == JOB ? UPDATE : k].off + place[k].at + 12 : k == PLACES ? code + ((const Fn *)(const void *)(meta + HEADER))[UPDATE].off + branch[0].at + 8 : (uint8_t *)(uintptr_t)worker;
        *p ^= 1;
        assert(!CODE() && !g_threads);
        *p ^= 1;
        assert(!memcmp(before, code, SIZE));
    }
    fns--;
    assert(!CODE()), fns++; // one is missing
    assert(CODE());
    assert(*worker == (0x14000000 | (0x8a0 - 0x3a0) / 4)); // always to the call
    assert(*(const uint32_t *)(const void *)(code + ((const Fn *)(const void *)(meta + HEADER))[UPDATE].off + 0x628) == (0x14000000 | (0x13cc - 0x628) / 4));
    assert(!os_code_seal(&place_));
    memcpy(g_level_node + 0x28, &(void *){g_level}, 8);
    for (int k = 0; k < PLACES; k++)
        for (int uneven = 0; uneven < (k == WAITS ? 2 : 1); uneven++) {
            const uint32_t plain = SIZE / 2 + ((const Fn *)(const void *)(meta + HEADER))[k == JOB ? UPDATE : k].off, from = place[k].at - (k == JOB ? 4 : 0);
            const uint32_t checks_before = checks();
            const State a = after(runs_at + plain + from, k, uneven);
            assert(checks() == checks_before);
            const State b = after(runs_at + plain - SIZE / 2 + from, k, uneven);
            assert(checks() == checks_before + 1 && !t_me->depth);
            assert(!memcmp(&a, &b, sizeof a));
            assert(a.x[11] == (k == JOB ? 124 : uneven ? 126 : 123) && !a.sp && (k != MAIN || a.x[7] == 0x12345678));
        }
    assert(!t_main), g_ready = 0;

    // What comes out of three frames.
    const uint64_t moved = 0x5000;
    g_bg3_moved = moved;
    for (int i = 0; i < 6; i++) {
        g_system[i] = (GameSystem){.index = (uint32_t)i, .any = i != 2 && i != 3, .on = 1, .run = 0x142000000 + (uint64_t)i * 16 + moved};
        g_node[i] = (GameNode){.system = &g_system[i], .world = i == 5 ? g_other : g_world};
    }
    g_node[0].next = g_next0, g_node[0].many = 2, g_node[1].next = g_next1, g_node[1].many = 1, g_node[2].next = g_next2, g_node[2].many = 2;
    memcpy(g_world + 0x68, &(void *){&g_node[0]}, 8), memcpy(g_world + 0x2cc, &(uint32_t){5}, 4);
    // By what they declare: 1 writes what 4 reads, 2 comes after 0 as the game says so, and 3 uses nothing of the others. So the longest is 1 and 4.
    static const uint32_t writes1[] = {7, 5000}, reads4[] = {5000 % 4096}, before2[] = {0};
    g_system[1].writes = (GameSet){.keys = writes1, .many = 2}, g_system[4].reads = (GameSet){.keys = reads4, .many = 1}, g_system[2].before = (GameSet){.keys = before2, .many = 1};
    pthread_t second;
    pthread_create(&second, NULL, other, NULL);
    for (int f = 1; f <= 3; f++) {
        frame(f);
        bg3_played_from = f > 1; // the first one behind the loading screen
        bg3_systems_frame(), assert(!g_ready && g_frames == (uint32_t)(f > 1 ? f - 1 : 0));
    }
    pthread_join(second, NULL);
    assert(g_longs == 2 && g_kept_for == 3); // in each of the three frames, for the second one
    assert(g_graph.n == 5 && g_graph.links == 5 && g_graph.counted == 5 && !g_again && !g_unknown && !g_cut);
    Sum s[5];
    for (int i = 0; i < 5; i++) s[i] = g_sums[place_of((const uint8_t *)&g_node[i], 0)], assert(s[i].times == 2);
    assert(near(s[1].work / 2, 30) && near(s[2].work / 2, 10) && near(s[3].work / 2, 20) && near(s[3].waits / 2, 5) && near(s[4].work / 2, 1) && s[4].waits == 0);
    assert(s[0].on_way == 2 && s[1].on_way == 2 && s[2].on_way == 0 && s[3].on_way == 2 && s[4].on_way == 0);
    double way = 0;
    for (int i = 0; i < 5; i++) way += s[i].way;
    assert(fabs(way - g_all.systems) < 0.01); // the pieces are the whole
    assert(near(g_all.ring / 2, 30) && near(g_all.server / 2, 5) && near(g_all.jobs / 2, 3) && near(g_all.others / 2, 2) && near(g_all.changes / 2, 4) && near(g_all.before / 2, 2));
    assert(near(g_all.systems / 2, 52) && near(g_all.nothing / 2, 12) && near(g_all.work / 2, 62) && near(g_all.own / 2, 30) && near(g_all.foreign / 2, 5) && near(g_all.longest / 2, 51));
    assert(g_declared == 1 && near(g_all.declared, 31));
    // Both frames were slow. The largest piece of the way comes first, and the three are the whole.
    assert(g_slow_told == 2 && g_most[0].node == place_of((const uint8_t *)&g_node[1], 0) && g_most[0].way >= g_most[1].way && g_most[1].way >= g_most[2].way && g_most[2].way > 0 && g_most[3].way == 0);
    assert(near(g_most[0].way + g_most[1].way + g_most[2].way, 52));
#define AFTER_IT(a, b) (int)(g_after[place_of((const uint8_t *)&g_node[a], 0)][place_of((const uint8_t *)&g_node[b], 0) / 64] >> place_of((const uint8_t *)&g_node[b], 0) % 64 & 1)
    for (int a = 0; a < 5; a++) for (int b = 0; b < 5; b++) assert(AFTER_IT(a, b) == ((a == 1 && b == 4) || (a == 4 && b == 1) || (a == 0 && b == 2) || (a == 2 && b == 0)));
    g_nodes[place_of((const uint8_t *)&g_node[3], 0)].alone = 1, compare_uses();
    for (int b = 0; b < 5; b++) assert(AFTER_IT(3, b) == (b != 3) && AFTER_IT(b, 3) == (b != 3));
    assert(near(g_all.main / 2, 59) && near(g_all.step / 2, 58));

    // The game has made its graph anew: that frame doesn't count, and the next one has the new one.
    GameNode copy = g_node[1];
    g_next0[0] = &copy, g_again = 0;
    bg3_systems_begins(MAIN, NULL), bg3_systems_begins(UPDATE, g_world), bg3_systems_begins(SYSTEM, &copy), sleep_ms(1), bg3_systems_ends(SYSTEM), bg3_systems_ends(UPDATE), bg3_systems_ends(MAIN);
    bg3_systems_frame(), assert(g_frames == 2 && g_unknown == 1 && g_again);
    bg3_systems_begins(MAIN, NULL), bg3_systems_begins(UPDATE, g_world), bg3_systems_begins(SYSTEM, &copy), sleep_ms(1), bg3_systems_ends(SYSTEM), bg3_systems_ends(UPDATE), bg3_systems_ends(MAIN);
    bg3_systems_frame(), assert(g_frames == 3 && place_of((const uint8_t *)&copy, 0) > 0 && place_of((const uint8_t *)&g_node[1], 0) < 0);

    // Names: from the numbers that the game gave its types.
    static uint32_t number[2] = {2, 3};
    char path[] = "/tmp/systems_test.XXXXXX";
    FILE *f = fdopen(mkstemp(path), "w");
    fprintf(f, "%llx ecl::TwoSystem\n%llx ecl::ThreeSystem\n", (unsigned long long)((uint64_t)(uintptr_t)&number[0] - moved), (unsigned long long)((uint64_t)(uintptr_t)&number[1] - moved));
    fclose(f), setenv("BG3_SYSTEMS_NAMES", path, 1);
    tell(3);
    assert(!g_frames && !strcmp(name(place_of((const uint8_t *)&g_node[2], 0)), "ecl::TwoSystem") && !strcmp(name(0), "142000000"));
    unlink(path);
    uint64_t took[2];
    for (int plain = 0; plain < 2; plain++) {
        const uint64_t since = os_monotonic_ns();
        for (int i = 0; i < 20000; i++) after(runs_at + plain * SIZE / 2 + ((const Fn *)(const void *)(meta + HEADER))[UPDATE].off + place[JOB].at - 4, JOB, 0);
        took[plain] = os_monotonic_ns() - since;
    }
    printf("ok, a check takes %.0f ns\n", (double)(took[0] - took[1]) / 20000);
}
