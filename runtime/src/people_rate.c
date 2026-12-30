// The game moves the bones of every figure of the level in every frame, those behind the camera too: in Act 3, standing in the
// Lower City, 144 figures of which about 9 were to be seen. This moves those far away only every few frames. They are still drawn,
// and still go where they go; only their pose stays as it was in between, as if they were filmed with fewer pictures.
//
//   BG3_PEOPLE_RATE=<metres>:<n>[,<metres>:<n>...]  from so far from the camera on, a figure is moved every nth frame (up to 4 steps,
//                                 from near to far); 1: the same as 20:3,30:10; 0 or unset: every frame, as the game does it.
//                                 A figure that no view has, neither the picture nor a shadow, is moved as if it were a step further.
//   BG3_CLOTH_RATE=<the same>     for their clothes and hair that hang freely, which cost more than their bones.
//                                 With BG3_AB=bones:<seconds>, cloth:<seconds> or bones+cloth:<seconds> in turns with the game's way,
//                                 with BG3_AB=party:<seconds> or scenes:<seconds> in turns without the exceptions below.
//
// The camera isn't close to those who play: with the controller the player's own figure is about 11 m away. So "near" has to reach
// well beyond that. When it is further from everyone in the picture, as in the view from above, all distances grow by as much:
// they count from CLOSE metres before the nearest figure that is seen.
//
// Bones: a check in the game's function for one figure, where it adds the time that has passed to the figure's animation. If it
// isn't the figure's turn, the time is put aside and the function left, as the game itself does with figures that needn't move.
// When it is, the figure gets all the time put aside, so that it moves at the right speed and what is to happen on the way (steps,
// sounds) still happens, only up to n-1 frames late. The animation also counts frames, and takes a gap for having been away: then
// it doesn't begin newly started movements from their start. So the count goes on as if there had been no frames in between.
// The server has figures of its own, by which it decides what hits and when. They aren't touched.
//
// Those who play in a scene never rest: the game puts them somewhere far away before it begins, and waits for something that happens
// to them there in the first one or two seconds. While they rested, the scene after the crash of the Nautiloid never began (log 318).
// A check in ecl::TimelineDummyAnimationThrottleSystem, which goes through all of them in every frame, notes who they are.
// With BG3_PEOPLE_CAST=<frames> only for so long after the game has first named them, and after each time they begin to move again.
// That system does nothing while the game loads. So nobody rests then either, or the scene would begin a second or two late.
//
// Members of the party and their clothes move in every frame, wherever the camera is: they are what one looks at. The same goes for
// all who are seen while a conversation or a scene has the camera (conversation.c); the ship in the sky moved in jerks before.
//
// Cloth: a check at the start of the game's function for one piece. It is left the same way. A piece whose figure rests too gets
// its turn after the figure has moved, or it would hang where the figure was before. The game evens out the time step it gives the
// simulation over about a hundred frames; that value is set here, or the cloth would fly after a figure that has walked on.
//
// The figures' turns are spread by their address, so that not all fall into the same frame.
#include "people_rate.h"
#include "keep.h"
#include "people_distance.h"
#include "conversation.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, STEPS = 4, SETS = 1024, WAYS = 8, OLD = 120, CLOSE = 11, CAST = 256, FRESH = 30 };
static const uint64_t MOVE = 0x1424a1140;  // (rdi: the system, rsi: the world, rdx: the figure's parts)
static const uint64_t CLOTH = 0x14247f910; // (rdi: a piece of cloth, rsi: its world, xmm0: how much time has passed)
static const uint64_t SCENES = 0x142242ba0; // (rsi: the world); at ONE, x6 is what the flags of one who plays in a scene are in
enum { BEGIN = 0x284, ONE = 0x3dc }; // from BEGIN on it is known that the game runs
#define FIRST 0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */, 0xa9bf388d /* stp x13, x14, [x4, #-16]! */, 0xa9bf3083 /* stp x3, x12, [x4, #-16]! */
static const uint32_t scenes_there[4] = {FIRST}, begin_there[4] = {0x91072082 /* add x2, x4, #0x1c8 */, 0x9101808d /* add x13, x4, #0x60 */, 0x91054088 /* add x8, x4, #0x150 */, 0x9100c089 /* add x9, x4, #0x30 */};
static const uint32_t one_there[4] = {0xf9400042 /* ldr x2, [x2] */, 0x394090cd /* ldrb w13, [x6, #36] */, 0x1100fc28 /* add w8, w1, #63 */, 0x6a01003f /* tst w1, w1 */};
enum { TIME = 0x450, TIME_END = 0x478, LEAVE = 0x574 }; // in MOVE: where the time is added, and where it leaves
static const uint32_t time_there[10] = {0xfd401420 /* ldr d0, [x1, #40] */, 0x1e22c031 /* fcvt d17, s1 */, 0x6e080622 /* mov v2.d[0], v17.d[0] */,
                                        0x1e602851 /* fadd d17, d2, d0 */, 0x6e080622, 0xfd002020 /* str d0, [x1, #64] */, 0xfd001422 /* str d2, [x1, #40] */,
                                        0xbd003021 /* str s1, [x1, #48] */, 0xbd415ce0 /* ldr s0, [x7, #348] */, 0xbd003420 /* str s0, [x1, #52] */};
static const uint32_t leave_there[8] = {0x9102e084 /* add x4, x4, #0xb8 */, 0xa8c13083 /* ldp x3, x12, [x4], #16 */, 0xa8c1388d /* ldp x13, x14, [x4], #16 */,
                                        0xa8c1148f /* ldp x15, x5, [x4], #16 */, 0xf8408490 /* ldr x16, [x4], #8 */, 0x52800011 /* mov w17, #0 */,
                                        0xa8c17bfd /* ldp x29, x30, [sp], #16 */, 0xd65f03c0 /* ret */};
static const uint32_t cloth_start[7] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */, 0xa9bf3883 /* stp x3, x14, [x4, #-16]! */,
                                        0xd100e084 /* sub x4, x4, #0x38 */, 0xf94070f6 /* ldr x22, [x7, #224] */, 0xf10002df /* cmp x22, #0 */, 0xaa0603ee /* mov x14, x6 */};

uint64_t bg3_rate_bones_go_on, bg3_rate_bones_leave, bg3_rate_cloth_go_on, bg3_rate_scenes_go_on, bg3_rate_first_go_on, bg3_rate_begin_go_on;
uint32_t bg3_rate_ran, bg3_rate_runs; // whether the game was running when that system was last there, and the time before
uint32_t bg3_rate_bones_on, bg3_rate_cloth_on; // 0: off just now
extern char bg3_rate_bones_hook[], bg3_rate_cloth_hook[], bg3_rate_scenes_hook[], bg3_rate_first_hook[], bg3_rate_begin_hook[];
#ifdef __APPLE__
#define STORE(r, s) "adrp x16, _" s "@PAGE\n str " r ", [x16, _" s "@PAGEOFF]\n"
#else
#define STORE(r, s) "adrp x16, " s "\n str " r ", [x16, :lo12:" s "]\n"
#endif
#define ADD_TIME "ldr d0, [x1, #40]\n fcvt d17, s1\n mov v2.d[0], v17.d[0]\n fadd d17, d2, d0\n mov v2.d[0], v17.d[0]\n" \
                 "str d0, [x1, #64]\n str d2, [x1, #40]\n str s1, [x1, #48]\n ldr s0, [x7, #348]\n"
__asm__(".text\n"
        ".p2align 4\n.globl " SYM("bg3_rate_bones_hook") "\n" SYM("bg3_rate_bones_hook") ":\n"
        LOAD("w17", "bg3_rate_bones_on") "cbz w17, 1f\n"
        "ldrb w17, [x7, #0x168]\n cbz w17, 1f\n"                              // the server's figures have no pictures
        "ldr x17, [x3, #0x10]\n cbz x17, 1f\n ldr x17, [x17]\n cbz x17, 1f\n" // nor have some others
        KEEP
        "mov x0, x17\n mov x1, sp\n add x2, sp, #160\n" // where x0 to x15 and v1 come back from
        "bl " SYM("bg3_rate_bones") "\n"
        "mov x17, x0\n"
        BRING_BACK
        "tbnz w17, #0, 2f\n"
        ADD_TIME "lsr x17, x17, #32\n str w17, [x1, #52]\n"
        LOAD("x16", "bg3_rate_bones_go_on") "br x16\n"
        "1: " ADD_TIME "str s0, [x1, #52]\n"
        LOAD("x16", "bg3_rate_bones_go_on") "br x16\n"
        "2: " LOAD("x16", "bg3_rate_bones_leave") "br x16\n"

        ".p2align 4\n.globl " SYM("bg3_rate_first_hook") "\n" SYM("bg3_rate_first_hook") ":\n"
        LOAD("w17", "bg3_rate_ran") STORE("w17", "bg3_rate_runs") STORE("wzr", "bg3_rate_ran")
        "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n"
        LOAD("x16", "bg3_rate_first_go_on") "br x16\n"

        ".p2align 4\n.globl " SYM("bg3_rate_begin_hook") "\n" SYM("bg3_rate_begin_hook") ":\n"
        "mov w17, #1\n" STORE("w17", "bg3_rate_ran")
        "add x2, x4, #0x1c8\n add x13, x4, #0x60\n add x8, x4, #0x150\n add x9, x4, #0x30\n"
        LOAD("x16", "bg3_rate_begin_go_on") "br x16\n"

        ".p2align 4\n.globl " SYM("bg3_rate_scenes_hook") "\n" SYM("bg3_rate_scenes_hook") ":\n"
        KEEP
        "mov x0, x6\n"
        "bl " SYM("bg3_rate_plays") "\n"
        BRING_BACK
        LOAD("x16", "bg3_rate_scenes_go_on")
        "ldr x2, [x2]\n ldrb w13, [x6, #36]\n add w8, w1, #63\n tst w1, w1\n br x16\n"

        ".p2align 4\n.globl " SYM("bg3_rate_cloth_hook") "\n" SYM("bg3_rate_cloth_hook") ":\n"
        LOAD("w17", "bg3_rate_cloth_on") "cbz w17, 1f\n"
        KEEP
        "mov x0, x7\n add x1, sp, #144\n" // where v0 comes back from
        "bl " SYM("bg3_rate_cloth") "\n"
        "mov w17, w0\n"
        BRING_BACK
        "cbz w17, 1f\n"
        "ldr x16, [x4], #8\n mov w17, #0\n ret\n" // as the game's functions return
        "1: stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x3, x14, [x4, #-16]!\n sub x4, x4, #0x38\n"
        LOAD("x16", "bg3_rate_cloth_go_on") "br x16\n");

typedef struct { float far; volatile float now; uint32_t every; } Step; // from how many metres on; now: with what is added at the moment, squared
typedef struct { Step of[STEPS]; uint32_t n; } Plan;
static Plan g_bones, g_cloth;
// What is known of a figure, by its root, or of a piece of cloth. Only one thread at a time has to do with either, but another
// may look at a figure for its cloth. An entry nobody has asked for in a while is taken for another figure.
typedef struct {
    const void *of;
    uint32_t frame;       // when it was last asked for
    uint32_t waited;      // how often since it moved
    uint32_t moves;       // how often it has moved; of cloth: how often its figure had when it moved itself
    uint32_t every, seen; // of a figure: the last answer
    uint32_t slow;        // cloth: its time step was set here
    uint32_t since;       // when it was new, or came back
    float time[2];        // put aside
} Known;
static Known g_known[SETS][WAYS];
static uint32_t g_frame, g_moved[2], g_rested[2];
static uint32_t g_nearest = 0x7f800000; // of the figures seen in this frame, squared; the bits of a float, which compare like the float

// Who plays in a scene, by what their flags are in, and the frame it was last said in. Only one thread at a time writes.
static struct { const void *of; uint32_t frame, since; } g_cast[CAST][WAYS]; // since: when that began
static uint32_t g_plays, g_cast_for; // BG3_PEOPLE_CAST=<frames>: only for so long they never rest; 0: always

static uint32_t g_party_on = 1; // the party's own figures and their cloth move in every frame, too (BG3_AB=party: for comparing)
static uint32_t g_scene; // whether a conversation or a scene has the camera: who is seen then moves in every frame, however far away
static uint32_t mix(const void *p) { return (uint32_t)(((uint64_t)(uintptr_t)p >> 4) * 0x9e3779b97f4a7c15u >> 40); }
static Known *known(const void *of, int make) {
    const uint32_t now = __atomic_load_n(&g_frame, __ATOMIC_RELAXED);
    Known *set = g_known[mix(of) % SETS];
    for (int i = 0; i < WAYS; i++)
        if (__atomic_load_n(&set[i].of, __ATOMIC_ACQUIRE) == of) return &set[i];
    for (int i = 0; make && i < WAYS; i++) {
        const void *was = __atomic_load_n(&set[i].of, __ATOMIC_ACQUIRE);
        if (was && now - __atomic_load_n(&set[i].frame, __ATOMIC_RELAXED) < OLD) continue;
        if (!__atomic_compare_exchange_n(&set[i].of, &was, of, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) continue;
        __atomic_store_n(&set[i].frame, now - OLD, __ATOMIC_RELAXED), set[i].slow = 0;
        return &set[i];
    }
    return NULL; // no room: it moves in every frame
}
__attribute__((used)) void bg3_rate_plays(const void *flags) {
    const uint32_t now = __atomic_load_n(&g_frame, __ATOMIC_RELAXED), set = mix(flags) % CAST;
    int at = 0;
    for (int i = 0; i < WAYS; i++) {
        if (g_cast[set][i].of == flags) { at = i; break; }
        if (now - g_cast[set][i].frame > now - g_cast[set][at].frame || !g_cast[set][i].of) at = i; // the one not named for longest
    }
    if (g_cast[set][at].of != flags || now - g_cast[set][at].frame > FRESH) __atomic_store_n(&g_cast[set][at].since, now, __ATOMIC_RELAXED);
    __atomic_store_n(&g_cast[set][at].frame, now, __ATOMIC_RELAXED), __atomic_store_n(&g_cast[set][at].of, flags, __ATOMIC_RELEASE);
    __atomic_fetch_add(&g_plays, 1, __ATOMIC_RELAXED);
}
enum { NO, NEWLY, LONG_SINCE }; // how it plays in a scene
static int plays(const void *flags) {
    const uint32_t now = __atomic_load_n(&g_frame, __ATOMIC_RELAXED), set = mix(flags) % CAST;
    for (int i = 0; i < WAYS; i++)
        if (__atomic_load_n(&g_cast[set][i].of, __ATOMIC_ACQUIRE) == flags) return now - __atomic_load_n(&g_cast[set][i].frame, __ATOMIC_RELAXED) > FRESH ? NO : !g_cast_for || now - __atomic_load_n(&g_cast[set][i].since, __ATOMIC_RELAXED) < g_cast_for ? NEWLY : LONG_SINCE;
    return NO;
}
// Every how many frames, for a distance from the camera (squared). Below 0: nobody knows where the camera is.
static uint32_t every(const Plan *p, float apart, int seen) {
    uint32_t i = 0;
    while (i < p->n && apart >= p->of[i].now) i++;
    if (!seen && apart >= 0 && i < p->n) i++;
    return i ? p->of[i - 1].every : 1;
}
// Notes that it is asked for in this frame. Returns 0 if it is new, or was away.
static int goes_on(Known *k) {
    const uint32_t now = __atomic_load_n(&g_frame, __ATOMIC_RELAXED), last = k->frame;
    __atomic_store_n(&k->frame, now, __ATOMIC_RELAXED);
    if (now - last <= 2) return k->waited++, 1; // the frames are counted by another thread
    k->waited = 0, k->time[0] = k->time[1] = 0, k->since = now;
    return 0;
}
static int its_turn(const Known *k, uint32_t n, uint32_t phase) {
    return k->waited >= n || !((__atomic_load_n(&g_frame, __ATOMIC_RELAXED) + phase) % n);
}
static uint32_t bits(float f) {
    uint32_t b;
    memcpy(&b, &f, 4);
    return b;
}

static void note_nearest(float apart) {
    uint32_t was = __atomic_load_n(&g_nearest, __ATOMIC_RELAXED);
    const uint32_t b = bits(apart);
    while (b < was && !__atomic_compare_exchange_n(&g_nearest, &was, b, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
}

typedef struct { uint8_t a[0x18]; float at[3]; } Picture; // the root of a figure
// `x`: the game's registers. x[0]: the game's count of frames, x[1]: the figure's animation, x[2]: how its time passes, x[7]: the
// system, x[13]: the figure's flags. `time`: what has passed. Returns 1 if the figure rests, or the system's own time, shifted by 32.
__attribute__((used)) uint64_t bg3_rate_bones(const Picture *p, uint64_t *x, float *time) {
    uint8_t *const of = (uint8_t *)(uintptr_t)x[1];
    float other;
    memcpy(&other, (const uint8_t *)(uintptr_t)x[7] + 0x15c, 4);
    const int seen = ((const uint8_t *)(uintptr_t)x[13])[0x24] >> 1 & 1; // by any view since it last moved
    const float apart = bg3_people_apart(p->at);
    const int cast = plays((const void *)(uintptr_t)x[13]);
    uint32_t n = !__atomic_load_n(&bg3_rate_runs, __ATOMIC_RELAXED) || cast == NEWLY ? 1 : every(&g_bones, apart, seen);
    const uint32_t ours = __atomic_load_n(&g_party_on, __ATOMIC_RELAXED) && bg3_party_has(p);
    if (ours || (seen && __atomic_load_n(&g_scene, __ATOMIC_RELAXED))) n = 1;
    if (seen && apart >= 0) note_nearest(apart);
    Known *k = known(p, 1);
    if (k) {
        const int on = goes_on(k);
        if (cast && __atomic_load_n(&g_frame, __ATOMIC_RELAXED) - k->since < g_cast_for) n = 1;
        __atomic_store_n(&k->every, n, __ATOMIC_RELAXED), __atomic_store_n(&k->seen, (uint32_t)seen, __ATOMIC_RELAXED);
        if (on) {
            k->time[0] += *time, k->time[1] += other;
            if (!its_turn(k, n, mix(p))) return __atomic_fetch_add(&g_rested[0], 1, __ATOMIC_RELAXED), 1;
            *time = k->time[0], other = k->time[1];
            k->waited = 0, k->time[0] = k->time[1] = 0;
            uint32_t last, kind; // the animation's count of frames, and how its time passed
            memcpy(&last, of + 0x38, 4), memcpy(&kind, of + 0x14, 4);
            x[0] = last + 1, of[0x48] &= kind == (uint32_t)x[2] ? 0xfc : 0xfe; // 1: there was a gap, 2: that or its time passes differently
        }
        __atomic_fetch_add(&k->moves, 1, __ATOMIC_RELAXED);
    }
    __atomic_fetch_add(&g_moved[0], 1, __ATOMIC_RELAXED);
    return (uint64_t)bits(other) << 32;
}
// Returns whether the piece rests.
__attribute__((used)) int bg3_rate_cloth(uint8_t *cloth, float *time) {
    const uint64_t *piece = *(const uint64_t *const *)(void *)(cloth + 0xe0);
    const Picture *p = piece ? bg3_people_root(piece) : NULL;
    Known *k = p ? known(cloth, 1) : NULL, *figure = p ? known(p, 0) : NULL;
    if (figure && __atomic_load_n(&g_frame, __ATOMIC_RELAXED) - __atomic_load_n(&figure->frame, __ATOMIC_RELAXED) > 2) figure = NULL;
    if (k) {
        const int seen = figure ? (int)__atomic_load_n(&figure->seen, __ATOMIC_RELAXED) : 1;
        const uint32_t n = (__atomic_load_n(&g_party_on, __ATOMIC_RELAXED) && bg3_party_has(p)) || (seen && __atomic_load_n(&g_scene, __ATOMIC_RELAXED)) ? 1 : every(&g_cloth, bg3_people_apart(p->at), seen);
        const uint32_t moves = figure ? __atomic_load_n(&figure->moves, __ATOMIC_RELAXED) : 0, rate = figure ? __atomic_load_n(&figure->every, __ATOMIC_RELAXED) : 1;
        uint32_t frames = 1; // that it moves by now
        if (goes_on(k)) {
            k->time[0] += *time;
            int turn = its_turn(k, n, mix(p));
            if (n > 1 && rate > 1) turn = (moves != k->moves && (n <= rate || k->waited >= n)) || k->waited >= n + rate;
            if (!turn) return __atomic_fetch_add(&g_rested[1], 1, __ATOMIC_RELAXED), 1;
            *time = k->time[0], frames = k->waited, k->waited = 0, k->time[0] = 0;
        }
        k->moves = moves;
        if (n > 1 || k->slow) { // the time step of the simulation, which the game evens out
            const float step = *time < 0.25f ? *time : 0.25f;
            memcpy(cloth + 0x1b8, &step, 4), k->slow = n > 1 || frames > 1;
        }
    }
    __atomic_fetch_add(&g_moved[1], 1, __ATOMIC_RELAXED);
    return 0;
}

static float g_more; // how many metres are added to every distance at the moment
static void reach(Plan *p) {
    for (uint32_t i = 0; i < p->n; i++) {
        const float now = p->of[i].far > 0 ? p->of[i].far + g_more : 0; // 0: everyone, always
        p->of[i].now = now * now;
    }
}
static int plan(const char *name, Plan *p) {
    const char *e = getenv(name);
    p->n = 0;
    if (!e || !*e || !strcmp(e, "0")) return 0;
    for (const char *at = strcmp(e, "1") ? e : "20:3,30:10";; at++) {
        char *end;
        const float far = strtof(at, &end);
        if (end == at || *end != ':' || p->n == STEPS || !(far >= 0) || (p->n && far < p->of[p->n - 1].far)) break;
        at = end + 1;
        const long n = strtol(at, &end, 10);
        if (end == at || n < 1 || n > 60) break;
        p->of[p->n++] = (Step){far, far * far, (uint32_t)n};
        if (!*end) return 1;
        if (*(at = end) != ',') break;
    }
    fprintf(stderr, "[rate] %s=%s isn't <metres>:<frames>,...; it stays off\n", name, e);
    return p->n = 0;
}
static void jump(uint8_t *from, const char *to) {
    const uint32_t code[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t at = (uint64_t)(uintptr_t)to;
    memcpy(from, code, 8), memcpy(from + 8, &at, 8);
}
static void tell(const char *what, const Plan *p) {
    char line[200];
    int n = 0;
    for (uint32_t i = 0; i < p->n; i++) n += snprintf(line + n, sizeof line - (size_t)n, "%s every %u frames from %g m on", i ? "," : "", p->of[i].every, (double)p->of[i].far);
    fprintf(stderr, "[rate] %s:%s\n", what, line);
}
int bg3_people_rate_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *cast_for = getenv("BG3_PEOPLE_CAST");
    g_cast_for = cast_for && atoi(cast_for) > 0 ? (uint32_t)atoi(cast_for) : 0;
    const int bones = plan("BG3_PEOPLE_RATE", &g_bones), cloth = plan("BG3_CLOTH_RATE", &g_cloth);
    if (!bones && !cloth) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t move = code_size, piece = code_size, scenes = code_size;
    for (uint32_t i = 0; i < fns; i++) {
        if (f[i].va == MOVE) move = f[i].off;
        if (f[i].va == CLOTH) piece = f[i].off;
        if (f[i].va == SCENES) scenes = f[i].off;
    }
    if (!bg3_people_watch || (bones && (move + LEAVE + sizeof leave_there > code_size || memcmp(code + move + TIME, time_there, sizeof time_there) || memcmp(code + move + LEAVE, leave_there, sizeof leave_there) ||
                                         scenes + ONE + sizeof one_there > code_size || memcmp(code + scenes + ONE, one_there, sizeof one_there) ||
                                         memcmp(code + scenes, scenes_there, sizeof scenes_there) || memcmp(code + scenes + BEGIN, begin_there, sizeof begin_there))) ||
        (cloth && (piece + sizeof cloth_start > code_size || memcmp(code + piece, cloth_start, sizeof cloth_start)))) {
        fprintf(stderr, "[rate] the game's code isn't what was expected; all figures move in every frame\n");
        return g_bones.n = g_cloth.n = 0;
    }
    if (bones) {
        bg3_rate_bones_go_on = runs_at + move + TIME_END, bg3_rate_bones_leave = runs_at + move + LEAVE, bg3_rate_bones_on = 1;
        bg3_rate_first_go_on = runs_at + scenes + 16, jump(code + scenes, bg3_rate_first_hook);
        bg3_rate_begin_go_on = runs_at + scenes + BEGIN + 16, jump(code + scenes + BEGIN, bg3_rate_begin_hook);
        bg3_rate_scenes_go_on = runs_at + scenes + ONE + sizeof one_there, jump(code + scenes + ONE, bg3_rate_scenes_hook);
        jump(code + move + TIME, bg3_rate_bones_hook), tell("bones", &g_bones);
    }
    if (cloth) {
        bg3_rate_cloth_go_on = runs_at + piece + 16, bg3_rate_cloth_on = 1;
        jump(code + piece, bg3_rate_cloth_hook), tell("cloth", &g_cloth);
    }
    return 1;
}
void bg3_people_rate_frame(void) {
    static uint32_t on[2];
    if (!g_bones.n && !g_cloth.n) return;
    __atomic_store_n(&g_party_on, (uint32_t)!bg3_ab_off("party"), __ATOMIC_RELAXED);
    __atomic_store_n(&g_scene, (uint32_t)(bg3_conversation_on() && !bg3_ab_off("scenes")), __ATOMIC_RELAXED);
    const uint32_t bones = g_bones.n && !bg3_ab_off("bones"), cloth = g_cloth.n && !bg3_ab_off("cloth");
    __atomic_store_n(&bg3_rate_bones_on, bones, __ATOMIC_RELAXED), __atomic_store_n(&bg3_rate_cloth_on, cloth, __ATOMIC_RELAXED);
    on[0] += bones, on[1] += cloth;
    const uint32_t b = __atomic_exchange_n(&g_nearest, 0x7f800000, __ATOMIC_RELAXED);
    if (b != 0x7f800000) { // else nobody was seen, or the bones aren't looked at just now: it stays
        float apart;
        memcpy(&apart, &b, 4);
        g_more = __builtin_sqrtf(apart) - CLOSE;
        if (g_more < 0) g_more = 0;
        reach(&g_bones), reach(&g_cloth);
    }
    if (__atomic_add_fetch(&g_frame, 1, __ATOMIC_RELAXED) % 300) return;
    for (int i = 0; i < 2; i++) {
        const uint32_t moved = __atomic_exchange_n(&g_moved[i], 0, __ATOMIC_RELAXED), rested = __atomic_exchange_n(&g_rested[i], 0, __ATOMIC_RELAXED);
        if (on[i]) fprintf(stderr, "[rate] per frame: %.1f %s moved, %.1f rested\n", (double)moved / on[i], i ? "pieces of cloth" : "figures", (double)rested / on[i]);
        if (!i && on[0]) fprintf(stderr, "[rate] per frame: %.1f who play in a scene, they never rest\n", (double)__atomic_exchange_n(&g_plays, 0, __ATOMIC_RELAXED) / 300);
        if (i) on[0] = on[1] = 0;
    }
    if (g_more > 0 && (bones || cloth)) fprintf(stderr, "[rate] the camera is far from everyone; all distances are %.1f m longer\n", (double)g_more);
}
