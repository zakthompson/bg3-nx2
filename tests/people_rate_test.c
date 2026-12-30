// Figures far away that move every few frames: stand-ins for the game's code with the same instructions, how often a figure comes
// to move, that its time and its count of frames go on without gaps, and that every register comes out as it went in.
#include "../platform/os/os.h"
#include "../runtime/src/people_rate.c"
#include <assert.h>
#include <stddef.h>

static int g_off_bones, g_off_cloth;
int bg3_ab_off(const char *name) { return !strcmp(name, "bones") ? g_off_bones : !strcmp(name, "cloth") ? g_off_cloth : 0; }
uint32_t bg3_people_watch = 1;
static int g_conversation;
static const void *g_friend; // a member of the party
int bg3_conversation_on(void) { return g_conversation; }
int bg3_party_has(const void *who) { return who && who == g_friend; }
static float g_camera[3];
static int g_no_camera;
float bg3_people_apart(const float *at) {
    float d = 0;
    for (int i = 0; i < 3; i++) d += (at[i] - g_camera[i]) * (at[i] - g_camera[i]);
    return g_no_camera ? -1 : d;
}
const void *bg3_people_root(const uint64_t *of) { return (const void *)(uintptr_t)of[1]; }

static uint64_t g_code, g_in[16], g_out[16];
static double g_vin[32][2], g_vout[32][2];
static OsCode g_place;
enum { AT_MOVE = 0x40, AT_CLOTH = 0x1000, AT_SCENES = 0x2000, SIZE = 0x4000 };

static void call(void) { // g_code with g_in and g_vin
    const uint64_t all[5] = {(uint64_t)(uintptr_t)g_in, (uint64_t)(uintptr_t)g_out, (uint64_t)(uintptr_t)g_vin, (uint64_t)(uintptr_t)g_vout, g_code};
    __asm__ volatile(
        "ldp x19, x20, [%0]\n ldp x21, x24, [%0, #16]\n ldr x25, [%0, #32]\n"
        "ldp q0, q1, [x21]\n ldp q2, q3, [x21, #32]\n ldp q4, q5, [x21, #64]\n ldp q6, q7, [x21, #96]\n"
        "ldp q8, q9, [x21, #128]\n ldp q10, q11, [x21, #160]\n ldp q12, q13, [x21, #192]\n ldp q14, q15, [x21, #224]\n"
        "ldp q16, q17, [x21, #256]\n ldp q18, q19, [x21, #288]\n ldp q20, q21, [x21, #320]\n ldp q22, q23, [x21, #352]\n"
        "ldp q24, q25, [x21, #384]\n ldp q26, q27, [x21, #416]\n ldp q28, q29, [x21, #448]\n ldp q30, q31, [x21, #480]\n"
        "ldp x0, x1, [x19]\n ldp x2, x3, [x19, #16]\n ldp x4, x5, [x19, #32]\n ldp x6, x7, [x19, #48]\n"
        "ldp x8, x9, [x19, #64]\n ldp x10, x11, [x19, #80]\n ldp x12, x13, [x19, #96]\n ldp x14, x15, [x19, #112]\n"
        "blr x25\n"
        "stp x0, x1, [x20]\n stp x2, x3, [x20, #16]\n stp x4, x5, [x20, #32]\n stp x6, x7, [x20, #48]\n"
        "stp x8, x9, [x20, #64]\n stp x10, x11, [x20, #80]\n stp x12, x13, [x20, #96]\n stp x14, x15, [x20, #112]\n"
        "stp q0, q1, [x24]\n stp q2, q3, [x24, #32]\n stp q4, q5, [x24, #64]\n stp q6, q7, [x24, #96]\n"
        "stp q8, q9, [x24, #128]\n stp q10, q11, [x24, #160]\n stp q12, q13, [x24, #192]\n stp q14, q15, [x24, #224]\n"
        "stp q16, q17, [x24, #256]\n stp q18, q19, [x24, #288]\n stp q20, q21, [x24, #320]\n stp q22, q23, [x24, #352]\n"
        "stp q24, q25, [x24, #384]\n stp q26, q27, [x24, #416]\n stp q28, q29, [x24, #448]\n stp q30, q31, [x24, #480]\n"
        : : "r"(all)
        : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x19", "x20", "x21",
          "x22", "x23", "x24", "x25", "x30", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15",
          "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31", "cc", "memory");
}
static void numbers(void) {
    for (int i = 0; i < 16; i++) g_in[i] = 0x1111111111111111u * (unsigned)i;
    for (int i = 0; i < 32; i++) g_vin[i][0] = i + 0.5, g_vin[i][1] = -i;
}
typedef struct { uint64_t of[2]; uint8_t a[8]; float at[3]; uint8_t flags[0x30]; } Figure; // its root, then what its flags are in
typedef struct { uint8_t a[0x14]; uint32_t kind; uint8_t b[0x10]; double now; float step, other; uint32_t frame; uint8_t c[4]; double before; uint8_t gap; } Moves;
_Static_assert(offsetof(Moves, now) == 0x28 && offsetof(Moves, frame) == 0x38 && offsetof(Moves, before) == 0x40 && offsetof(Moves, gap) == 0x48, "");
static uint32_t g_ticks = 1000; // the game's own count of frames
static uint8_t g_system[0x170];
// The middle of the game's function with a figure whose time goes on by `step`. Returns whether it went on.
static int moves(Figure *f, Moves *m, float step, int client) {
    static uint64_t stack[0x100 / 8];
    const void *holder = f, *parts[13] = {[2] = f ? &holder : NULL};
    const float other = step * 2;
    const uint32_t frame = m->frame;
    g_system[0x168] = (uint8_t)client, memcpy(g_system + 0x15c, &other, 4);
    if (frame + 1 < g_ticks) m->gap |= 3; // as the game does it before
    numbers();
    for (int i = 0; i < 8; i++) stack[i + (0xb8 / 8)] = 0x700u + (unsigned)i; // for x3, x12 to x15 and x5, and where to return to
    g_in[0] = g_ticks, g_in[1] = (uint64_t)(uintptr_t)m, g_in[2] = 1, g_in[3] = (uint64_t)(uintptr_t)parts, g_in[4] = (uint64_t)(uintptr_t)stack;
    g_in[7] = (uint64_t)(uintptr_t)g_system, g_in[13] = (uint64_t)(uintptr_t)(f ? f->flags : g_system), g_vin[1][0] = 0;
    memcpy(&g_vin[1][0], &step, 4);
    g_code = (uint64_t)(uintptr_t)g_place.exec + AT_MOVE + TIME, call();
    if (g_out[4] != g_in[4]) { // it left
        const uint64_t want[16] = {g_in[0], g_in[1], g_in[2], 0x700, (uint64_t)(uintptr_t)stack + 0xb8 + 56, 0x705, g_in[6], g_in[7],
                                   g_in[8], g_in[9], g_in[10], g_in[11], 0x701, 0x702, 0x703, 0x704};
        assert(!memcmp(g_out, want, sizeof want) && !memcmp(g_vin, g_vout, sizeof g_vin) && m->frame == frame);
        return 0;
    }
    for (int i = 1; i < 16; i++) assert(g_out[i] == g_in[i]);
    for (int i = 3; i < 32; i++) assert(i == 17 || !memcmp(g_vin[i], g_vout[i], 16));
    float s0, s1;
    double d2;
    memcpy(&s0, g_vout[0], 4), memcpy(&s1, g_vout[1], 4), memcpy(&d2, g_vout[2], 8);
    assert(s0 == other && s1 == m->step && d2 == m->now && m->now == m->before + (double)m->step && g_vout[1][1] == g_vin[1][1] && g_vout[2][1] == g_vin[2][1]);
    m->frame = (uint32_t)g_out[0], m->kind = (uint32_t)g_out[2]; // what the game does next
    return 1;
}
typedef struct { uint64_t a[0xe0 / 8]; const void *piece; uint8_t b[0xd0]; float step; } Cloth;
_Static_assert(offsetof(Cloth, piece) == 0xe0 && offsetof(Cloth, step) == 0x1b8, "");
static float g_passed;
static int hangs(Cloth *c, float step) { // likewise for a piece of cloth; g_passed: the time it got
    static uint64_t stack[17];
    numbers();
    stack[16] = 0x5678, g_in[4] = (uint64_t)(uintptr_t)(stack + 16), g_in[7] = (uint64_t)(uintptr_t)c, memcpy(&g_vin[0][0], &step, 4);
    g_code = (uint64_t)(uintptr_t)g_place.exec + AT_CLOTH, call();
    for (int i = 0; i < 16; i++) assert(i == 0 || i == 4 || g_out[i] == g_in[i]);
    for (int i = 1; i < 32; i++) assert(!memcmp(g_vin[i], g_vout[i], 16));
    assert(g_out[4] == (uint64_t)(uintptr_t)(stack + 17) && g_vout[0][1] == g_vin[0][1]);
    memcpy(&g_passed, g_vout[0], 4);
    return g_out[0] != g_in[0];
}
static float g_someone = 25; // how far the nearest figure in the picture is, squared; 0: there is none
static void next(void) {
    if (g_someone) note_nearest(g_someone);
    g_ticks++, bg3_people_rate_frame();
}

// The game goes through those who play in a scene, and comes to this one.
static void named(Figure *f) {
    static const uint64_t under = 0x4321, *const holder = &under;
    numbers(), g_in[6] = (uint64_t)(uintptr_t)f->flags, g_in[2] = (uint64_t)(uintptr_t)&holder, g_in[1] = 7;
    g_code = (uint64_t)(uintptr_t)g_place.exec + AT_SCENES + ONE, call();
    for (int i = 0; i < 16; i++) assert(g_out[i] == (i == 2 ? (uint64_t)(uintptr_t)holder : i == 13 ? f->flags[0x24] : i == 8 ? 7 + 63 : g_in[i]));
    assert(!memcmp(g_vin, g_vout, sizeof g_vin));
}
// That system's first instructions, and those once it knows that the game runs.
static void system_runs(int running) {
    static uint64_t stack[0x100];
    const uint64_t sp = (uint64_t)(uintptr_t)(stack + 0x80);
    numbers(), g_in[4] = sp, g_code = (uint64_t)(uintptr_t)g_place.exec + AT_SCENES, call();
    for (int i = 0; i < 16; i++) assert(g_out[i] == (i == 4 ? sp - 48 : g_in[i]));
    assert(stack[0x7e] == g_in[15] && stack[0x7f] == g_in[5] && stack[0x7c] == g_in[13] && stack[0x7d] == g_in[14] && stack[0x7a] == g_in[3] && stack[0x7b] == g_in[12]);
    if (!running) return;
    numbers(), g_in[4] = sp, g_code = (uint64_t)(uintptr_t)g_place.exec + AT_SCENES + BEGIN, call();
    for (int i = 0; i < 16; i++) assert(g_out[i] == (i == 2 ? sp + 0x1c8 : i == 13 ? sp + 0x60 : i == 8 ? sp + 0x150 : i == 9 ? sp + 0x30 : g_in[i]));
    assert(!memcmp(g_vin, g_vout, sizeof g_vin));
}

int main(void) {
    static uint8_t meta[HEADER + 4 * sizeof(Fn)];
    const Fn f[4] = {{0x140001000, 0, 0}, {CLOTH, AT_CLOTH, 0}, {MOVE, AT_MOVE, 0}, {SCENES, AT_SCENES, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    assert(!os_code_alloc(&g_place, SIZE));
    uint8_t *const code = g_place.rw;
    const uint64_t runs = (uint64_t)(uintptr_t)g_place.exec;
    const uint32_t none = 0xd503201f /* nop */, ret = 0xd65f03c0;
    for (int i = 0; i < SIZE; i += 4) memcpy(code + i, &none, 4);
    memcpy(code + AT_MOVE + TIME, time_there, sizeof time_there), memcpy(code + AT_MOVE + TIME_END, &ret, 4);
    memcpy(code + AT_MOVE + LEAVE, leave_there, sizeof leave_there), memcpy(code + AT_CLOTH, cloth_start, sizeof cloth_start);
    memcpy(code + AT_SCENES + ONE, one_there, sizeof one_there), memcpy(code + AT_SCENES + ONE + 16, &ret, 4);
    memcpy(code + AT_SCENES, scenes_there, 16), memcpy(code + AT_SCENES + BEGIN, begin_there, 16), memcpy(code + AT_SCENES + BEGIN + 16, &ret, 4);
    const uint32_t down[] = {0xa8c17bfd /* ldp x29, x30, [sp], #16 */, ret};
    memcpy(code + AT_SCENES + 16, down, sizeof down);
#define LEAVES (memcpy(code + AT_MOVE + LEAVE + 24, &none, 4)) /* nobody has put x29 and x30 on the stack here */
    static uint8_t before[SIZE];
    memcpy(before, code, SIZE);
#define SET(bones, cloth) (setenv("BG3_PEOPLE_RATE", bones, 1), setenv("BG3_CLOTH_RATE", cloth, 1), bg3_people_rate_code(meta, 4, code, SIZE, runs))
    assert(!bg3_people_rate_code(meta, 4, code, SIZE, runs) && !SET("0", "")); // nobody asked for it
    static const char *const wrong[] = {"x", "20", "20:", "20:0", "20:61", "-5:3", "20:3,", "20:3,10:5", "20:3;30:5", "1:1,2:2,3:3,4:4,5:5", "nan:3"};
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) assert(!SET(wrong[i], "0") && !SET("0", wrong[i]));
    const uint32_t needs[] = {AT_MOVE + TIME, AT_MOVE + TIME_END - 4, AT_MOVE + LEAVE, AT_MOVE + LEAVE + 28, AT_CLOTH, AT_CLOTH + 24, AT_SCENES + ONE, AT_SCENES + ONE + 12, AT_SCENES + 12, AT_SCENES + BEGIN};
    for (int i = 0; i < 10; i++) { // something else is there
        memset(code + needs[i], 0, 4), assert(!SET("1", "1") && !g_bones.n && !g_cloth.n);
        memcpy(code + needs[i], before + needs[i], 4), assert(!memcmp(before, code, SIZE));
    }
    assert(!bg3_people_rate_code(meta, 3, code, SIZE, runs) && !bg3_people_rate_code(meta, 2, code, SIZE, runs) && !bg3_people_rate_code(meta, 4, code, AT_CLOTH, runs)); // a function is missing
    bg3_people_watch = 0, assert(!SET("1", "1")), bg3_people_watch = 1; // nobody looks for the cameras
    assert(!memcmp(before, code, SIZE));
    assert(SET("1", "10:4") && g_bones.n == 2 && g_bones.of[0].far == 20 && g_bones.of[0].every == 3 && g_bones.of[1].far == 30 && g_bones.of[1].every == 10);
    LEAVES;
    // Instead of what the game's function for cloth does: takes its frame down again.
    const uint32_t hung[] = {0x9100e084 /* add x4, x4, #0x38 */, 0xd2801320 /* mov x0, #0x99 */, 0xa8c13883 /* ldp x3, x14, [x4], #16 */,
                             0xa8c1148f /* ldp x15, x5, [x4], #16 */, 0xf8408490 /* ldr x16, [x4], #8 */, 0xa8c17bfd /* ldp x29, x30, [sp], #16 */, ret};
    memcpy(code + AT_CLOTH + 16, hung, sizeof hung);
    assert(!os_code_seal(&g_place));
    system_runs(1), assert(!bg3_rate_runs), system_runs(1), assert(bg3_rate_runs); // known from the second frame on

    static Figure far[200];
    static Moves m[200];
    static uint32_t count[200], when[10];
    for (int i = 0; i < 200; i++) far[i].at[0] = 31, far[i].flags[0x24] = 0x3e, m[i].frame = g_ticks - 1, m[i].kind = 1;
    // Far away: each is moved at once, then every 10th frame, by all the time that has passed, and as if no frame had been left out.
    for (int t = 0; t < 101; t++) {
        for (int i = 0; i < 200; i++) {
            const uint32_t frame = m[i].frame;
            const int did = moves(&far[i], &m[i], 0.25f, 1);
            assert(did || t), count[i] += (uint32_t)did;
            if (!did) continue;
            assert(m[i].frame == frame + 1 && !m[i].gap && m[i].now == 0.25 * (t + 1) && m[i].other == 2 * m[i].step && m[i].step <= 2.5f);
            if (t > 20) when[t % 10]++;
        }
        next();
    }
    for (int i = 0; i < 200; i++) assert(count[i] >= 11 && count[i] <= 12);
    for (int i = 0; i < 10; i++) assert(when[i] > 5 * 8 && when[i] < 40 * 8); // of 20 in each of 8 rounds
    // Near: every frame, and its count of frames goes on without a gap though the game's is ahead by now.
    Figure *a = &far[0];
    Moves *b = &m[0];
    a->at[0] = 19;
    for (int t = 0; t < 30; t++) assert(moves(a, b, 0.25f, 1) && !b->gap), next();
    assert(b->now == 0.25 * 131 && b->frame != g_ticks);
#define TIMES(set) ({ int n_ = 0; for (int t = 0; t < 60; t++) set, n_ += moves(a, b, 0.25f, 1), next(); n_; })
#define ABOUT(n, x, seen) ({ int is_ = TIMES((a->at[0] = x, a->flags[0x24] = 0x3c | seen)); assert(is_ >= n && is_ <= n + 1); })
    ABOUT(20, 25, 2), ABOUT(6, 25, 0), ABOUT(20, 5, 0), ABOUT(6, 500, 0), ABOUT(6, 500, 2); // nobody sees it: one step further
    a->at[0] = 31;
    while (moves(a, b, 0.25f, 1)) next();
    next(), a->at[0] = 5, a->flags[0x24] = 0x3e, assert(moves(a, b, 0.25f, 1)), next(); // comes near: at once
    // The camera is 26 m from everyone, 15 more than usual: so all distances are.
    g_someone = 26 * 26, next(), assert(g_more == 15);
    ABOUT(60, 34, 2), ABOUT(20, 36, 2), ABOUT(20, 44, 2), ABOUT(6, 46, 2);
    g_someone = 0, a->flags[0x24] = 0x3c, a->at[0] = 12, next();
    int turns3 = 0;
    for (int t = 0; t < 3; t++, next()) turns3 += moves(a, b, 0.25f, 1);
    assert(turns3 < 3); // the first may be overdue, but of the two after it at most one is its turn
    next(), assert(g_more == 15); // nobody is seen: it stays as it was
    a->flags[0x24] = 0x3e, assert(moves(a, b, 0.25f, 1)), next(), assert(g_more == 1); // and this one is 12 m away
    g_someone = 25, next(), assert(!g_more);
    // While the game loads nobody rests.
    a->at[0] = 500, a->flags[0x24] = 0x3c, system_runs(0), system_runs(0), assert(TIMES((void)0) == 60), system_runs(1), system_runs(1), assert(TIMES((void)0) <= 7);
    // Who plays in a scene never rests, for as long as the game names them.
    a->at[0] = 500, a->flags[0x24] = 0x3c;
    assert(TIMES((void)0) <= 7 && TIMES(named(a)) == 60 && TIMES(named(&far[1])) <= 30 + 7 && TIMES((void)0) <= 7);
    // Or only for a while after it was first named, and again after a pause.
    for (int i = 0; i < 40; i++) next();
    g_cast_for = 60, assert(TIMES(named(a)) == 60 && TIMES(named(a)) <= 11);
    for (int i = 0; i < 40; i++) next();
    assert(TIMES(named(a)) == 60 && TIMES(named(a)) <= 11);
    for (int i = 0; i < 40; i++) named(a), next(); // still named, but it didn't move for a while
    assert(TIMES(named(a)) == 60 && TIMES(named(a)) <= 11), g_cast_for = 0;
    static Figure cast[600];
    for (int i = 0; i < 600; i++) named(&cast[i]);
    int known_now = 0;
    for (int i = 0; i < 600; i++) known_now += plays(cast[i].flags);
    assert(known_now > 590), next(), a->flags[0x24] = 0x3e;
    a->at[0] = 31, g_no_camera = 1, assert(TIMES((void)0) == 60), g_no_camera = 0;
    // Its time passes differently from now on: the game is told so, but not of a gap.
    a->at[0] = 5, b->kind = 2, b->gap = 0, assert(moves(a, b, 0.25f, 1) && b->gap == 2), b->gap = 0, next();
    // It was away for a while: then the game's own way with a gap.
    for (int t = 0; t < 5; t++) next();
    assert(moves(a, b, 0.25f, 1) && b->gap == 3 && b->frame == g_ticks && b->step == 0.25f), b->gap = 0, next();
    a->at[0] = 31;
    assert(moves(a, b, 0.25f, 0) && moves(NULL, b, 0.25f, 1)); // the server's, and one without a picture
    while (moves(a, b, 0.25f, 1)) next();
    g_off_bones = 1, next(), assert(moves(a, b, 0.25f, 1)), next(), assert(moves(a, b, 0.25f, 1));
    g_off_bones = 0, next(), assert(TIMES((void)0) <= 8);

    // In a conversation whoever is seen moves in every frame, however far away; the others don't.
    a->flags[0x24] = 0x3e, a->at[0] = 200, next();
    for (int t = 0; t < 40; t++) moves(a, b, 0.25f, 1), next();
    assert(TIMES((void)0) <= 8);
    g_conversation = 1, next(), moves(a, b, 0.25f, 1), next(), assert(TIMES((void)0) == 60);
    a->flags[0x24] = 0, next(), assert(TIMES((void)0) < 60), a->flags[0x24] = 0x3e;
    g_conversation = 0, next(), assert(TIMES((void)0) <= 8);

    // Members of the party in every frame, seen or not; only they.
    g_friend = a, next(), moves(a, b, 0.25f, 1), next(), assert(TIMES((void)0) == 60);
    a->flags[0x24] = 0, next(), assert(TIMES((void)0) == 60), a->flags[0x24] = 0x3e;
    g_friend = b, next(), assert(TIMES((void)0) <= 8), g_friend = NULL;

    // Cloth: every 4th frame from 10 m on, with all the time, and a time step for the simulation that is never too long.
    static Cloth c;
    Figure wearer = {.at = {15}, .flags = {[0x24] = 0x3e}};
    Moves w = {.frame = g_ticks - 1, .kind = 1};
    uint64_t piece[2] = {0, (uint64_t)(uintptr_t)&wearer};
    assert(hangs(&c, 0.03125f) && g_passed == 0.03125f), next(); // hangs nowhere yet
    c.piece = piece, c.step = 7;
    float sum = 0, all = 0;
    int n = 0;
    for (int t = 0; t < 41; t++, next()) {
        all += 0.03125f;
        if (!hangs(&c, 0.03125f)) continue;
        n++, sum += g_passed, assert(sum == all && c.step == g_passed && g_passed <= 0.125f);
    }
    assert(n >= 11 && n <= 12);
    for (int t = 0; t < 8; t++, next()) if (hangs(&c, 0.5f)) assert(c.step == 0.25f);
    wearer.at[0] = 5, assert(hangs(&c, 0.03125f)), next(); // near again: the simulation's time step is put right once
    assert(hangs(&c, 0.03125f) && c.step == 0.03125f), next(), c.step = 9, assert(hangs(&c, 0.03125f) && c.step == 9), next();
    // With a figure that rests as well, it has its turn when the figure has, whichever of them comes first in a frame.
    wearer.at[0] = 40;
    for (int first = 0; first < 2; first++) {
        int late = 0, turns = 0;
        for (int t = 0; t < 100; t++, next()) {
            int cloth = 0;
            if (first) cloth = hangs(&c, 0.03125f);
            const int did = moves(&wearer, &w, 0.03125f, 1);
            if (!first) cloth = hangs(&c, 0.03125f);
            if (t < 12) { late = did; continue; }
            assert(cloth == (first ? late : did)), late = did, turns += cloth;
        }
        assert(turns >= 8 && turns <= 9);
    }
    // Also near by, where the figure moves in every frame: every 2nd frame from 0 m on, with all the time, wherever the camera is.
    const Plan was = g_cloth;
    assert(setenv("BG3_CLOTH_RATE", "0:2,15:4,25:10", 1) == 0 && plan("BG3_CLOTH_RATE", &g_cloth) && g_cloth.n == 3);
    for (int far = 0; far < 2; far++) {
        g_someone = far ? 50 * 50 : 25, next(), wearer.at[0] = far ? 50 : 5;
        for (int t = 0; t < 12; t++, next()) moves(&wearer, &w, 0.03125f, 1), hangs(&c, 0.03125f);
        int turns = 0;
        for (int t = 0; t < 40; t++, next()) {
            assert(moves(&wearer, &w, 0.03125f, 1));
            if (hangs(&c, 0.03125f)) turns++, assert(g_passed == 0.0625f && c.step == g_passed);
        }
        assert(turns == 20);
    }
    g_someone = 25, next(), wearer.at[0] = 30, g_conversation = 1, next(); // and in a conversation in every frame
    for (int t = 0; t < 12; t++, next()) moves(&wearer, &w, 0.03125f, 1), hangs(&c, 0.03125f);
    for (int t = 0; t < 12; t++, next()) moves(&wearer, &w, 0.03125f, 1), assert(hangs(&c, 0.03125f) && g_passed == 0.03125f);
    g_conversation = 0, g_friend = &wearer, next(); // and that of a member of the party
    for (int t = 0; t < 12; t++, next()) moves(&wearer, &w, 0.03125f, 1), hangs(&c, 0.03125f);
    for (int t = 0; t < 12; t++, next()) moves(&wearer, &w, 0.03125f, 1), assert(hangs(&c, 0.03125f) && g_passed == 0.03125f);
    g_friend = NULL, next();
    g_someone = 25, g_cloth = was, next();
    g_off_cloth = 1, next();
    for (int t = 0; t < 9; t++) assert(hangs(&c, 0.03125f) && g_passed == 0.03125f), next();
    puts("ok");
}
