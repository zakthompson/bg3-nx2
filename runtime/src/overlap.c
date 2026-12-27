// BG3_OVERLAP: GameThread works out the next frame while the last one is still being drawn.
//
// 1 alone gains nothing: the animations of who is seen only begin after the last job of the drawing, and the update's fifth system already needs
// what they produce. 9 and 11 let them begin early; what those gain isn't measured yet (docs/overlap.md).
//
// In the game's own order GameThread updates the level, lets the drawing start, and stands still (or helps) until the last of the drawing's
// jobs has ended. Only then does it begin the next update. But the first part of an update changes nothing that is drawn. So:
//
//   1  later    GameThread begins the next update as soon as the drawing has gathered its inputs (it has opened all its groups of jobs, a
//               millisecond after the signal), and waits right before the first system that moves something: ecl::CharacterManager. All
//               before it is input, the game's rules, the interface's lists and sound. What in that part does touch the drawing is held
//               back (HOLDS_SYNC and the others below), and the drawing has its own copy of the clock
//   2  sooner   ONLY FOR MEASURING what more there would be to gain: where it waits, it doesn't wait for the last job but for the groups
//               with jobs that look for what is seen: 58, 70 and 00 of each view (hold_first.c). But three of the jobs after them still
//               read where an object is (1423aae30, 1423b0ab0, 142884800), which the update then changes: an object that moves can be in
//               two places in one picture. To play with this, they would need the places of the frame before.
//               GameThread also does the last job itself, which takes back the marks "has changed" of all objects: done later, it would
//               take back those of the new frame as well. When that job's own turn comes it does nothing
//   3  both
//   9  animated As 1, but the animations of who is seen don't wait for the
//               drawing's last job. The jobs that look for what is seen are the last to read nearly all that the animations write. So GameThread
//               waits for those, does the last job itself as with 2, lets the animations begin, and goes on. The recording still reads a few
//               of their words later
//  11  both       as 9, but it doesn't wait before ecl::CharacterManager for the rest of the drawing: only before ecl::AnimationUpdateSystem.
//               What is seen has been looked for by then, but as with 2 the recording can find an object that moves where it is a frame later
// +16  helps      with 9 and 11: GameThread doesn't stand still until it is known what is seen, but clears the groups with the physics and the
//               scripts' garbage meanwhile (BESIDES) with the game's own function, which does other jobs as long as they aren't done. Without
//               this it only turns to them afterwards, which took 2 ms of every frame on the console (logs 252 and 253). BG3_AB=helps:<seconds>
//               compares the two
//   4          for BG3_WATCH: GameThread waits as in the game, but what is held back with 1 is held back too, to see what is left
//
// With 2 GameThread waits a second time, now for all of the drawing, before ecl::AnimationUpdateSystem; what changes lamps, particles and the
// camera's matrices comes after it, and so do removing objects and the changes noted down by the systems. At the latest GameThread waits
// for the drawing before its next signal, so there are never more than two frames on their way, as before, and no input is later.
//
// Which systems these are, and which groups, comes from platform/mac/watch.c, which finds out what both sides really use; what that can't
// see is said there. Each system that only GameThread may run comes after everything before it in the update and before everything behind
// it, so while GameThread waits at one, no other part of the update is at work. If the system isn't in a frame, GameThread waits before its
// signal, and in the next frame it doesn't go on early.
//
//   BG3_OVERLAP=<1, 2, 3, 4, 9, 11, 25 or 27>
//   BG3_OVERLAP_UNTIL=<a>,<b>   other systems to wait at, by the address of their functions; 0: only before the signal
//   BG3_AB=overlap:<seconds>    in turns with the game's own order
//   BG3_OVERLAP_SLOWER=<ms>     only for tests on the Mac, where the drawing is through before the update has got anywhere: with BG3_TURNS=1
//                               the jobs of the drawing that read the level sleep this long before they begin, so that they meet the update
//                               as on the console
//
// The game's order comes back by itself in a frame in which something isn't as expected: in menus and while loading, when the groups are
// others, or when the last job was called with something else in the frame before.
#include "overlap.h"
#include "hold_first.h"
#include "turns.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, PLACES = 10 };
enum { LOOP, SIGNAL, WAIT, SYSTEM, LAST, OPENED, SYNC, EFFECTS, QUEUE, CALLS_LEFT };
#define SAVES {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */, \
               0xa9bf388d /* stp x13, x14, [x4, #-16]! */, 0xa9bf3083 /* stp x3, x12, [x4, #-16]! */}
static const uint64_t LOOPS = 0x142d1b5d0, LAST_JOB = 0x142490ff0, DRAWS = 0x1425fede0;
static const struct { uint64_t fn; uint32_t at, is[4]; } place[PLACES] = {
    [LOOP] = {LOOPS, 0x64, {0x39403076 /* ldrb w22, [x3, #12] */, 0x710002df /* cmp w22, #0 */, 0x54000ce1 /* b.ne 0x208 */, 0x58001b9c /* ldr x28, 0x3e0 */}},
    [SIGNAL] = {LOOPS, 0x198, {0xf9401467 /* ldr x7, [x3, #40] */, 0x910060e7 /* add x7, x7, #24 */, 0x58001497 /* ldr x23, 0x430 */, 0xf81f8c97 /* str x23, [x4, #-8]! */}},
    [WAIT] = {LOOPS, 0x1d8, {0xf9401466 /* ldr x6, [x3, #40] */, 0x5800133c /* ldr x28, 0x440 */, 0xf9400387 /* ldr x7, [x28] */, 0x52800042 /* mov w2, #2 */}},
    [SYSTEM] = {0x142af88a0, 0, SAVES}, // (rdi: the node)
    [LAST] = {LAST_JOB, 0, SAVES},      // (rdi: the job)
    [OPENED] = {DRAWS, 0x24a4, {0x91001076 /* add x22, x3, #4 */, 0x52800097 /* mov w23, #4 */, 0xb8f732d9 /* ldsetal w23, w25, [x22] */, 0xaa0303f6 /* mov x22, x3 */}},
    [SYNC] = {0x142491510, 0, SAVES},
    [EFFECTS] = {0x142492880, 0, {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0x9100c0fc /* add x28, x7, #48 */, 0x08dfff96 /* ldarb w22, [x28] */, 0x710002df /* cmp w22, #0 */}}, // (what follows branches on this cmp)
    [QUEUE] = {0x142af9670, 0, {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xf81f8c83 /* str x3, [x4, #-8]! */, 0x910040fc /* add x28, x7, #16 */, 0x53000b9b /* ubfx w27, w28, #0, #3 */}},
    [CALLS_LEFT] = {0x142af96a0, 0, SAVES}, // (rdi: the queue)
};
enum { LITERALS = 3, MORE = LITERALS + 1 }; // of LOOP, SIGNAL and WAIT, and where the branch in LOOP goes
static const uint32_t literal[LITERALS + 1] = {0x3e0, 0x430, 0x440, 0x208};

// The function that runs a system is also in the middle of two others. There "if the job isn't a system" becomes "always", so that
// they call it. In the second, turns.c has its check at that place and does the branch itself.
static const uint64_t UPDATE = 0x142d1e1b0, WAITS = 0x142d1af20, WAITS_GROUP = 0x142492000;
enum { ISNT = 0x628, CALLS = 0x13cc };
static const uint32_t ISNT_IS = 0x54006d21; // b.ne
// The group of the animations of who is seen begins after the last job's: that is its only entry in the list of groups before it, which the
// function that lets a group begin goes through (14249b864). When the last job's group is done, that calls the function for those after it.
// With ANIMATED GameThread calls it earlier, with that entry taken out for as long as the call lasts.
static const uint64_t BEGINS = 0x14249b830, ANIMATIONS_OF = 0x147d200c8;
enum { IN_USE = 1, HAS_BEGUN = 2, CLOSED = 4, IS_DONE = 8, FLAGS = 4, BEFORE = 0x268 };
static uint64_t g_begins;
extern uint64_t bg3_turns_on[];
enum { TURNS_WORKER = 0, TURNS_ISNT = 13 };

enum { WAITS_FOR = PLACES + MORE, ITS_GROUP, ENTRIES }; // the game's function that waits for a group, and the group with the jobs that move objects
uint64_t bg3_overlap_on[ENTRIES];
extern char bg3_overlap_hooks[];
void (*bg3_overlap_watch)(int what, const void *of);

#ifdef __APPLE__
#define SYM(s) "_" s
#define LOAD(r, n) "adrp x16, _bg3_overlap_on@PAGE\n add x16, x16, _bg3_overlap_on@PAGEOFF\n ldr " r ", [x16, #8*" n "]\n"
#else
#define SYM(s) s
#define LOAD(r, n) "adrp x16, bg3_overlap_on\n add x16, x16, :lo12:bg3_overlap_on\n ldr " r ", [x16, #8*" n "]\n"
#endif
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
// The check returns a function of the game to call now, or nothing, and is asked again after each. The game's stack has to be even at a
// call; what is pushed is where to go on, which only the function itself takes away again.
#define AT(n, of) KEEP "mov x1, " of "\n mov w0, #" n "\n 8: bl " SYM("bg3_overlap_at") "\n cbz x0, 9f\n"                             \
    "ldp x16, x7, [x0]\n ldp x6, x2, [x0, #16]\n ldr x4, [sp, #32]\n and x4, x4, #-16\n str x30, [x4, #-8]!\n blr x16\n"              \
    "mov w0, #4\n mov x1, #0\n b 8b\n 9:\n" BRING_BACK
#define THEN(n) LOAD("x16", n) "br x16\n"
#define HOLDS(n) "stp x29, x30, [sp, #-16]!\n" KEEP "mov w0, #" n "\n mov x1, x7\n ldr x2, [x4]\n bl " SYM("bg3_overlap_holds") "\n str x0, [sp, #136]\n" BRING_BACK "ldp x29, x30, [sp], #16\n cbnz x17, 1f\n"
#define RETURNS "1: ldr x16, [x4], #8\n mov w17, #0\n ret\n" // as if the function had done its work
__asm__(".text\n.p2align 10\n.globl " SYM("bg3_overlap_hooks") "\n" SYM("bg3_overlap_hooks") ":\n" // a hook every KiB, in the order of the places
        AT("1", "x3") "ldrb w22, [x3, #12]\n cbnz w22, 1f\n" LOAD("x28", "10") THEN("0") "1: " THEN("13")
        ".p2align 10\n" AT("0", "x3") "ldr x7, [x3, #40]\n add x7, x7, #24\n" LOAD("x23", "11") "str x23, [x4, #-8]!\n" THEN("1")
        ".p2align 10\n" KEEP "mov x0, x3\n bl " SYM("bg3_overlap_skips") "\n str x0, [sp, #136]\n" BRING_BACK "cbnz x17, 1f\n"
        "ldr x6, [x3, #40]\n" LOAD("x28", "12") "ldr x7, [x28]\n mov w2, #2\n" THEN("2") "1: b " SYM("bg3_overlap_hooks") "\n" // as if it had waited
        ".p2align 10\n stp x29, x30, [sp, #-16]!\n" AT("2", "x7")
        "adr x30, 1f\n stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n" THEN("3")
        "1:\n" AT("3", "x7") "ldp x29, x30, [sp], #16\n ret\n"
        ".p2align 10\n stp x29, x30, [sp, #-16]!\n" KEEP "mov x0, x7\n bl " SYM("bg3_overlap_last") "\n str x0, [sp, #136]\n" BRING_BACK "ldp x29, x30, [sp], #16\n"
        "cbnz x17, 1f\n stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n" THEN("4")
        "1: ldr x16, [x4], #8\n mov w17, #0\n ret\n" // as the job returns
        ".p2align 10\n stp x29, x30, [sp, #-16]!\n" KEEP "ldr x0, [x4, #0x78]\n bl " SYM("bg3_overlap_opened") "\n" BRING_BACK "ldp x29, x30, [sp], #16\n"
        "add x22, x3, #4\n mov w23, #4\n .inst 0xb8f732d9\n mov x22, x3\n" THEN("5")
        ".p2align 10\n" HOLDS("0") "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n" THEN("6") "1: " LOAD("x7", "15") "mov x6, #1\n" THEN("14")
        ".p2align 10\n" HOLDS("1") "stp x29, x30, [sp, #-16]!\n add x28, x7, #48\n ldarb w22, [x28]\n cmp w22, #0\n" THEN("7") RETURNS
        ".p2align 10\n" HOLDS("2") "stp x29, x30, [sp, #-16]!\n str x3, [x4, #-8]!\n add x28, x7, #16\n ubfx w27, w28, #0, #3\n" THEN("8") RETURNS
        ".p2align 10\n" HOLDS("3") "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n" THEN("9") RETURNS);

extern uint64_t g_bg3_moved;
// The game's clock of this frame. GameThread sets it at the start of its loop, while jobs of the drawing still read it; those get a copy made
// before the signal. They take the address from a word behind their code. Nothing but the drawing calls these functions.
enum { CLOCK_BYTES = 48, READERS = 10 };
_Static_assert(PLACES == 10 && WAITS_FOR == 14 && ITS_GROUP == 15, "the numbers in the hooks");
static const uint64_t CLOCK = 0x147d9deb0;
static uint8_t g_clock[CLOCK_BYTES] __attribute__((aligned(16)));
static const struct { uint64_t fn; uint32_t at, is; } reader[READERS] = {{0x142595e30, 0x11d0, 0x14}, {0x1425ec4b0, 0x4790, 0x20}, {0x142608e80, 0xa0b0, 8}, {0x1428a16f0, 0x6ef0, 8}, {0x1428a70d0, 0xf20, 8}, {0x142930ff0, 0x1b90, 8}, {0x142930ff0, 0x1c10, 0x18},
              {0x147444530, 0x78d0, 0x14}, {0x1474431f0, 0xf98, 0x14}, {0x147450690, 0x5d8, 0x20}};
extern volatile uint64_t bg3_played_from;
typedef struct { uint64_t fn, rdi, rsi, rdx; } Call;
enum { LATER = 1, SOONER = 2, ONLY_HOLDS = 4, ANIMATED = 8, HELPS = 16, LAST_FIRST = SOONER | ANIMATED, NOT_YET_NS = 50000000 };
static int g_ways;                    // LATER: GameThread begins the next frame at once; SOONER: it waits only for what still reads the level
static const uint64_t ADDS_EFFECTS = 0x1422e60e0; // ls::EffectsManager: adds the jobs of the next frame's effects, so this frame's have to be done
static uint64_t g_until[2];           // the functions of the systems before which GameThread waits: for what reads the level, and for all of the drawing
static uint64_t g_waits, g_waits_group, g_last_job, g_threads_at; // functions of the game, and where it keeps its pool of threads
static const uint8_t *g_event;        // what it hasn't waited for yet
static int g_met;                     // it came to that system in this frame
static int g_later;                   // it goes on at once in this frame
static int g_through;                 // it has seen the drawing of the last frame end
static __thread int t_game;           // this is GameThread
static struct { uint32_t nested, alone, helped, added[3], still_begun, animated, frames, early, late, sooner, wrong, again, full, met; uint64_t signalled, waits, begins, waited, drawing; uint64_t section, recording, opens, held, moves, syncs, begun, loop, update, beside, besides, most_besides, most_opens, most_waited, most_held, most_moves; } g_sum; // early: went on at once; late: waited only before the signal

// The way of one frame, from its signal to the next, in ns after the signal: added up for the frames that took longer than 35 ms and for the others
// of those in which GameThread went on early. "Drawn" is seen by GameThread only where it asks, so it's the last job's beginning that counts.
enum { AT_OPENED, AT_SEEN, AT_EARLY, AT_SYNC, AT_UPDATE, AT_LAST, AT_MEETS, AT_SIGNAL, STATIONS, SLOW_NS = 35000000 };
static uint64_t g_at[STATIONS];
static struct { uint32_t n; uint64_t at[STATIONS]; } g_way[2];
static void passes(int station) { if (!g_at[station]) g_at[station] = os_monotonic_ns(); }

static void took(uint64_t from, uint64_t *all, uint64_t *most) {
    const uint64_t ns = os_monotonic_ns() - from;
    *all += ns;
    if (ns > *most) *most = ns;
}

// Of the drawing of this frame. The thread that draws sets the job and then "opened"; GameThread clears both before its next signal, when
// all groups of the frame are done.
static uint64_t g_job, g_ran;         // the last job, and what it was called with when it last ran by itself
static int g_opened, g_as_known;      // as_known: the two were the same in the last frame
static uint64_t g_opened_at, g_ended_at; // when the groups were opened and when the last job began
static int g_taken;                   // the last job: 1 begun by itself, 2 by GameThread, 3 done by GameThread
static __thread int t_last;           // GameThread runs it just now: 1 about to begin, 2 in it
static uint64_t g_slower;             // ns
static void slows(uint64_t run) { // two at a time and never GameThread, so that there are threads left for the animations
    static const uint64_t reads[] = {0x142930ff0, 0x142884800, 0x1423aae30, 0x1423b0ab0, 0x142450da0, 0x142450db0};
    static int asleep;
    int is = 0;
    for (int i = 0; i < (int)(sizeof reads / sizeof *reads); i++) is |= run == reads[i];
    if (!is || !bg3_played_from || t_game) return;
    if (__atomic_fetch_add(&asleep, 1, __ATOMIC_ACQ_REL) < 2) os_sleep_ns(g_slower);
    __atomic_fetch_sub(&asleep, 1, __ATOMIC_ACQ_REL);
}
__attribute__((used)) void bg3_overlap_opened(uint64_t job) {
    g_job = job + 0x10, g_opened_at = os_monotonic_ns();
    __atomic_store_n(&g_opened, 1, __ATOMIC_RELEASE);
    if (bg3_overlap_watch) bg3_overlap_watch(OVERLAP_OPENS, NULL);
}
// The last job begins. 1: GameThread has already done it, so there is nothing to do.
__attribute__((used)) uint64_t bg3_overlap_last(uint64_t job) {
    if (t_last == 1) { t_last = 2; return 0; }
    g_ran = job, g_ended_at = os_monotonic_ns();
    if (t_last) { // while it waited in there it took on another job, and that was itself. See until_seen
        if (!g_sum.nested++) fprintf(stderr, "[overlap] the last job came to itself\n");
        return 1;
    }
    int was = 0;
    if (__atomic_compare_exchange_n(&g_taken, &was, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return 0;
    while (was == 2) os_sleep_ns(20000), was = __atomic_load_n(&g_taken, __ATOMIC_ACQUIRE); // the job has to stay until GameThread is through
    return 1;
}

// Three things that GameThread does early in its loop have to wait for the drawing too, so each is held back until that is through:
//   sync     first of all GameThread waits for every group of the drawing (at once, in the game's order), tidies up after it, and lets
//            the jobs run that update what was seen. Only its first wait stays where it was: for the jobs of the animations (14249bbe0,
//            in the group at 147d200c8), which mark what they moved. Many systems go through what is marked, and would miss what is
//            marked after them. The game lets that group begin only after the one with the drawing's last job (147d200c0)
//   effects  before its graph of systems the update lets the jobs begin that move all lamps and particles on, and waits for them
//   queues   GameThread also works off what other threads have left for it to do, which can be anything: one queue at the start of its loop,
//            one before the graph. Both come right before the signal, as if it had been left there a little later and this were already the
//            next update
// All these functions take one argument and give nothing back: the loop calls the sync as a method without more, the two before the graph are
// in a list of functions called with (object, time), and neither reads the time.
enum { HOLDS_SYNC, HOLDS_EFFECTS, HOLDS_QUEUE, HOLDS_CALLS, HELD, MANY = 32 };
static uint64_t g_runs_held[HELD];
static struct { int which; uint64_t of; } g_held[MANY]; // in the order in which they came
static int g_holds, g_done;                             // how many, and how many of those are done
static int g_drawing;                                   // GameThread went on, and hasn't yet seen the drawing end
static const uint64_t LOOPS_CALL = 0x142d1b648;         // the loop's own call for its queue; other calls of that function stay
// `back`: where the function would return to. 1: held back.
__attribute__((used)) uint64_t bg3_overlap_holds(int which, uint64_t of, uint64_t back) {
    if (!t_game || !g_drawing || (which == HOLDS_CALLS && back - g_bg3_moved != LOOPS_CALL)) return 0;
    for (int k = 0; k < g_holds; k++) if (g_held[k].which == which) g_sum.again++;
    if (g_holds == MANY) { // has never been seen. Nothing may get lost, so this waits for the last job here, and it runs now
        if (!g_sum.full++) fprintf(stderr, "[overlap] more is held back than there is room for\n");
        for (const uint64_t from = os_monotonic_ns(); !__atomic_load_n(&g_taken, __ATOMIC_ACQUIRE) && os_monotonic_ns() - from <= NOT_YET_NS;) os_sleep_ns(20000);
        return 0;
    }
    g_held[g_holds].which = which, g_held[g_holds++].of = of;
    if (which == HOLDS_SYNC && g_sum.begun) g_sum.loop += os_monotonic_ns() - g_sum.begun, g_sum.begun = 0;
    if (which == HOLDS_EFFECTS) g_sum.update = os_monotonic_ns(), passes(AT_UPDATE); // the systems are next
    if (which == HOLDS_SYNC) passes(AT_SYNC);
    if (which == HOLDS_SYNC) bg3_overlap_on[ITS_GROUP] = *(const volatile uint64_t *)(uintptr_t)(0x147d200c8 + g_bg3_moved), g_sum.syncs = os_monotonic_ns();
    else if (which == HOLDS_EFFECTS && g_sum.syncs) took(g_sum.syncs, &g_sum.moves, &g_sum.most_moves), g_sum.syncs = 0;
    return 1;
}

static struct { int what, step, n; const void *of; const uint8_t *event; unsigned char *group[BG3_VIEW_READERS]; int all, first, beside; } g_now; // what GameThread is waiting for
static const Call *call(uint64_t fn, uint64_t rdi, uint64_t rsi, uint64_t rdx) {
    static Call c;
    c.fn = fn, c.rdi = rdi, c.rsi = rsi, c.rdx = rdx;
    return &c;
}
static uint64_t last_group(void) { return *(const volatile uint64_t *)(uintptr_t)(0x147d200c0 + g_bg3_moved); }
// The thread that draws first gathers what changed, with the clock and the camera of the frame, opens all groups and adds the last job; that
// is about a millisecond after the signal. Then it works through the views itself, which takes nearly as long as all the drawing. Waits until then. 0: it doesn't come.
static int opened(void) {
    const uint64_t from = os_monotonic_ns();
    int is;
    while (!(is = __atomic_load_n(&g_opened, __ATOMIC_ACQUIRE)) && os_monotonic_ns() - from <= NOT_YET_NS) os_sleep_ns(50000);
    took(from, &g_sum.opens, &g_sum.most_opens);
    return is;
}
// The game's own function for waiting (142492000) can't be used for the groups of the drawing: it does other jobs meanwhile, and when it
// comes back from a long one, the drawing may have ended and cleared all its groups, so that nobody wakes it; and a group wakes only one of
// those who wait (byte 8 is 0), which for the last job's is the drawing thread. Both have been seen to stand still. So GameThread only looks
// whether a group is done, as the function that lets the next one begin does (14249b86c). It does no jobs in that time.
static void until_done(const void *group) {
    const uint32_t *flags = (const uint32_t *)(const void *)((const uint8_t *)group + FLAGS);
    while ((__atomic_load_n(flags, __ATOMIC_ACQUIRE) & (IN_USE | IS_DONE)) == IN_USE) os_sleep_ns(20000);
}
// The last job closes the group with what was seen, waits until its jobs are done, and does other jobs meanwhile. If GameThread runs it early, one
// of those can be the last job itself, whose own turn has come: that counted the group down twice, and the first one waited for ever. So
// GameThread begins with it only when nothing is left in that group but the one that the last job itself takes away.
static const uint64_t SEEN = 0x147d209a0;
static void until_seen(void) {
    const uint32_t *w = *(const uint32_t *const volatile *)(uintptr_t)(SEEN + g_bg3_moved);
    while ((__atomic_load_n(w + 1, __ATOMIC_ACQUIRE) & (IN_USE | CLOSED)) == IN_USE && __atomic_load_n(w, __ATOMIC_ACQUIRE) > 1) os_sleep_ns(20000);
}
static void until_drawn(void) { until_done((const void *)(uintptr_t)last_group()); }
// What the sync waits for besides the drawing: jobs that run beside it, but never beside an update. The step of the physics, what comes after that, and
// two jobs that collect the scripts' garbage (1427d4d80). The update adds them, for the next drawing to begin. None of them waits for the drawing.
// The game's function for waiting (142492000) also clears a group. As long as that hasn't happened the group counts as begun, and what is added to it runs at
// once. So with the sync held back, the scripts' garbage was collected while the same update used the scripts, and the game crashed. Waiting isn't
// enough, they have to be cleared too, in the sync's order, before the update adds to them.
enum { ALL_BESIDES = 3 };
static const uint64_t BESIDES[ALL_BESIDES] = {0x147d200b0, 0x147d200b8, 0x147d200d0};
static const uint8_t *beside(int i) { return *(const uint8_t *const volatile *)(uintptr_t)(BESIDES[i] + g_bg3_moved); }
static uint32_t flags_of(const uint8_t *group) { return __atomic_load_n((const uint32_t *)(const void *)(group + FLAGS), __ATOMIC_ACQUIRE); }
static const Call *clears(int helps) { // the next of them. NULL: all are cleared. helps: the game's function does the waiting. Only GameThread ever waits for these
    while (g_now.beside < ALL_BESIDES) {
        const uint8_t *group = beside(g_now.beside++);
        if (!group || !(flags_of(group) & IN_USE)) continue;
        const uint64_t from = os_monotonic_ns();
        if (!helps && !(flags_of(group) & IS_DONE)) until_done(group), g_sum.alone++, took(from, &g_sum.besides, &g_sum.most_besides);
        return call(g_waits_group, (uint64_t)(uintptr_t)group, 1, 0);
    }
    return NULL;
}
static void counts_added(void) { // before the held sync: the jobs this update has added to them. They would have run at once
    for (int i = 0; i < ALL_BESIDES; i++) {
        const uint8_t *group = beside(i);
        if (!group) continue;
        const uint32_t left = __atomic_load_n((const uint32_t *)(const void *)group, __ATOMIC_ACQUIRE);
        if (!(flags_of(group) & HAS_BEGUN)) g_sum.added[i] += left;
        else g_sum.still_begun++;
    }
}
static uint8_t *g_animations; // whose entry is taken out
static uint64_t g_before;
static const Call *begins(void) { // the animations. NULL: they have begun already, or something isn't as expected
    uint8_t *group = *(uint8_t *const volatile *)(uintptr_t)(ANIMATIONS_OF + g_bg3_moved);
    if (!group || (__atomic_load_n((const uint32_t *)(const void *)(group + FLAGS), __ATOMIC_ACQUIRE) & (IN_USE | HAS_BEGUN)) != IN_USE) return NULL;
    uint64_t before[2];
    memcpy(before, group + BEFORE, sizeof before);
    if (before[0] != last_group() || before[1]) return NULL;
    g_animations = group, g_before = before[0], g_sum.animated++;
    __atomic_store_n((uint64_t *)(void *)(group + BEFORE), 0, __ATOMIC_SEQ_CST);
    return call(g_begins, (uint64_t)(uintptr_t)group, 0, 0);
}
enum { SHORT, MEANWHILE, ITS_GROUPS, LAST_BEGINS, LAST_ENDS, EVENT, WAITED, SIGNAL_NOW, DRAWN, THEN_HELD, BEFORE_SIGNAL, ALONE, GOES_ON };
// The way through the waiting: returns what to call next, or nothing when GameThread may go on.
static const void *on(void) {
    if (g_animations) __atomic_store_n((uint64_t *)(void *)(g_animations + BEFORE), g_before, __ATOMIC_SEQ_CST), g_animations = NULL;
    for (;;) switch (g_now.step) {
    case SHORT:
        g_now.step = EVENT, g_now.n = 0;
        if (!(g_ways & LAST_FIRST) || !g_as_known || __atomic_load_n(&g_taken, __ATOMIC_ACQUIRE) == 3) break;
        if (!opened()) break;
        g_now.n = bg3_view_readers(g_now.group);
        if (g_now.n > 0) g_now.step = MEANWHILE, g_now.beside = g_now.first && (g_ways & HELPS) && !bg3_ab_off("helps") ? 0 : ALL_BESIDES;
        break;
    case MEANWHILE: {
        const Call *c = clears(1);
        if (c) { g_sum.helped++; return c; }
        g_now.step = ITS_GROUPS;
        break;
    }
    case ITS_GROUPS:
        while (g_now.n) until_done(g_now.group[--g_now.n]);
        until_seen();
        passes(AT_SEEN);
        g_now.step = LAST_BEGINS;
        break;
    case LAST_BEGINS: {
        int was = 0;
        g_now.step = EVENT;
        if (!__atomic_compare_exchange_n(&g_taken, &was, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { // everything is done already, or nearly
            if (g_now.first) until_drawn();
            break;
        }
        t_last = 1, g_now.step = LAST_ENDS, g_sum.sooner++;
        return call(g_last_job, g_job, 0, 0);
    }
    case LAST_ENDS:
        t_last = 0, g_now.step = EVENT;
        __atomic_store_n(&g_taken, 3, __ATOMIC_RELEASE);
        break;
    case EVENT:
        if (g_now.first) {
            g_now.first = 0;
            if (__atomic_load_n(&g_taken, __ATOMIC_ACQUIRE)) { // the animations may begin; GameThread waits for the drawing later
                g_now.step = ALONE, g_now.beside = 0, passes(AT_EARLY);
                const Call *c = begins();
                if (c) return c;
                break;
            }
            g_event = NULL, g_later = 0; // the views weren't as expected: in the game's order
        }
        // set by the last job. If GameThread did that itself, this only takes it back
        g_now.step = WAITED;
        return call(g_waits, *(const uint64_t *)(uintptr_t)g_threads_at, (uint64_t)(uintptr_t)g_now.event, 2);
    case WAITED: // now it may use what the drawing used
        g_sum.begins += g_sum.waits - g_sum.signalled;
        if (g_sum.update) { // how long the update has really run while the drawing did
            const uint64_t ended = __atomic_load_n(&g_ended_at, __ATOMIC_ACQUIRE), to = ended > g_opened_at && ended < g_sum.waits ? ended : g_sum.waits;
            if (to > g_sum.update) g_sum.beside += to - g_sum.update, g_sum.met++;
        }
        took(g_sum.waits, &g_sum.waited, &g_sum.most_waited);
        if (!__atomic_load_n(&g_taken, __ATOMIC_ACQUIRE)) g_sum.wrong++; // the last job can't have set the event
        else if (g_ended_at > g_opened_at) g_sum.section += g_ended_at - g_opened_at;
        if (bg3_overlap_watch) bg3_overlap_watch(OVERLAP_GOES_ON, NULL);
        if ((g_ways & SOONER) && g_now.what != OVERLAP_SIGNALS && !g_now.all) return NULL;
        g_now.step = SIGNAL_NOW;
        break;
    case SIGNAL_NOW: // the drawing of the last frame has to be through before the next may begin
        g_now.step = THEN_HELD;
        if ((g_ways & LAST_FIRST) && !g_through && __atomic_load_n(&g_opened, __ATOMIC_ACQUIRE)) {
            g_sum.waits = os_monotonic_ns(), g_now.step = DRAWN;
            until_drawn();
        }
        break;
    case DRAWN: {
        const uint64_t for_all = os_monotonic_ns() - g_sum.waits;
        g_through = 1, g_now.step = THEN_HELD;
        if (g_now.what == OVERLAP_SIGNALS) g_sum.drawing += for_all;
        else g_sum.recording += for_all;
        break;
    }
    case THEN_HELD:
        g_drawing = 0;
        if (g_now.n < 0) took(g_sum.waits, &g_sum.held, &g_sum.most_held);
        g_now.n = 0;
        for (int k = 0; k < g_holds; k++) {
            const int which = g_held[k].which;
            if (which == HELD || (which >= HOLDS_QUEUE && g_now.what != OVERLAP_SIGNALS)) continue;
            g_held[k].which = HELD, g_done++, g_now.n = -1, g_sum.waits = os_monotonic_ns();
            return call(g_runs_held[which], g_held[k].of, 0, 0);
        }
        if (g_done == g_holds) g_done = g_holds = 0;
        g_now.step = g_now.what == OVERLAP_SIGNALS ? BEFORE_SIGNAL : GOES_ON;
        break;
    case ALONE: {
        const Call *c = clears(0);
        if (c) return c;
        g_now.n = 0, g_now.step = GOES_ON;
        break;
    }
    case BEFORE_SIGNAL:
        g_through = 0;
        g_as_known = g_job && g_job == g_ran;
        g_opened = 0, g_job = g_ran = 0;
        __atomic_store_n(&g_taken, 0, __ATOMIC_RELEASE);
        return NULL;
    default: return NULL;
    }
}
static const void *owes(int what, const void *of, int all) {
    g_now.all = all, g_now.event = g_event, g_now.what = what, g_now.of = of, g_now.step = SHORT;
    g_event = NULL, g_sum.waits = os_monotonic_ns();
    return on();
}
static void way_ends(void) { // before the next signal
    const uint64_t from = g_sum.signalled, now = os_monotonic_ns();
    g_at[AT_OPENED] = g_opened_at, g_at[AT_LAST] = g_ended_at, g_at[AT_SIGNAL] = now;
    if (from && g_at[AT_EARLY] && now - from < 1000000000) {
        const int slow = now - from > SLOW_NS;
        g_way[slow].n++;
        for (int i = 0; i < STATIONS; i++) if (g_at[i] > from) g_way[slow].at[i] += g_at[i] - from;
    }
    memset(g_at, 0, sizeof g_at);
}
__attribute__((used)) const void *bg3_overlap_at(int what, const void *of) {
    const void *next = NULL;
    int asked = 0;
    switch (what) {
    case OVERLAP_SIGNALS: // it has to have waited by now, whatever this frame was like
        t_game = 1;
        if (g_event) { g_sum.late++, next = owes(what, of, 0); break; }
        g_now.what = what, g_now.of = of, g_now.all = 0, g_now.step = SIGNAL_NOW, next = on();
        break;
    case OVERLAP_SYSTEM:
        if (t_game && g_ways) {
            const uint8_t *system = *(const uint8_t *const *)(const void *)((const uint8_t *)of + 0x20);
            const uint64_t runs = system ? *(const uint64_t *)(const void *)(system + 0x18) - g_bg3_moved : 0;
            const int all = runs && (runs == g_until[1] || ((g_ways & LAST_FIRST) == ANIMATED && runs == g_until[0]) || (runs == ADDS_EFFECTS && g_drawing));
            if (runs && runs == g_until[0]) {
                g_met = 1;
                // From here on things move while the recording may still read where they are. The console doesn't tell where it crashed, so this is written
                // down at once: if it is the last line of a log, that is what to look at.
                static uint32_t times;
                if (g_drawing && (g_ways & LAST_FIRST) == LAST_FIRST && g_at[AT_EARLY] && g_ended_at < g_opened_at)
                    fprintf(stderr, "[overlap] %u: things move, and the drawing isn't through, %.1f ms after the signal\n", ++times, (double)(os_monotonic_ns() - g_sum.signalled) / 1e6);
            }
            if (runs != g_until[0] && !all) break;
            if (!runs) break;
            passes(AT_MEETS);
            if (g_drawing && g_holds && !g_done) counts_added();
            if (g_ways == ONLY_HOLDS && bg3_overlap_watch) bg3_overlap_watch(OVERLAP_HELD, NULL);
            if (g_event) next = owes(what, of, all);
            else if (all || (g_ways == ONLY_HOLDS && g_drawing)) g_now.what = what, g_now.of = of, g_now.all = 1, g_now.step = SIGNAL_NOW, next = on();
        }
        break;
    case OVERLAP_GOES_ON:
        g_now.step = GOES_ON;
        if (g_event && g_later && (g_ways & ANIMATED) && g_as_known) { // not yet, but what the animations need
            g_now.all = 0, g_now.event = g_event, g_now.what = what, g_now.of = of, g_now.first = 1, g_now.step = SHORT, g_sum.waits = os_monotonic_ns();
            next = on(), asked = 1;
            break;
        }
        if (g_event && g_later) { g_now.what = what, g_now.of = of, g_now.beside = 0, g_now.step = ALONE, next = on(), asked = 1; break; } // not yet
        if (g_event) next = owes(what, of, 0), asked = 1;
        break;
    case OVERLAP_WAITED:
        next = on(), what = g_now.what, of = g_now.of, asked = what == OVERLAP_GOES_ON;
        break;
    }
    if (next) return next;
    if (bg3_overlap_watch && !asked) bg3_overlap_watch(what, of);
    if (what == OVERLAP_SIGNALS) memcpy(g_clock, (const void *)(uintptr_t)(CLOCK + g_bg3_moved), CLOCK_BYTES), way_ends(), g_sum.signalled = os_monotonic_ns();
    return NULL;
}
// GameThread has let the drawing start and would now wait until that has read all it needs. of: the loop's object. 1: not in the game's way.
__attribute__((used)) uint64_t bg3_overlap_skips(const uint8_t *of) {
    const int met = g_met;
    g_met = 0, g_sum.frames++;
    if (!g_ways || !bg3_played_from || of[0xc] || bg3_ab_off("overlap")) return 0; // of[0xc]: the game ends
    if (g_ways == ONLY_HOLDS) { g_drawing = met; return 0; }
    g_later = (g_ways & LATER) && met && opened() && (!(g_ways & ANIMATED) || g_as_known); // else the wait for them would be one for all of the drawing
    if (!g_later && !((g_ways & SOONER) && g_as_known)) return 0;
    g_sum.begun = os_monotonic_ns(), g_sum.update = 0, g_drawing = 1, g_sum.early += (uint32_t)g_later, g_event = *(const uint8_t *const *)(const void *)(of + 0x28) + 0xc;
    return 1;
}
void bg3_overlap_frame(void) {
    static uint32_t shown;
    if (!g_ways || ++shown < 600) return;
    shown = 0;
    const uint32_t n = g_sum.frames ? g_sum.frames : 1;
    fprintf(stderr, "[overlap] %u frames, %u went on at once, %u before the last job, %u with the animations early; ms on average (at most): for the drawing to begin %.2f (%.1f), before the sync %.2f, with the animations until the update %.2f (%.1f); THE UPDATE BESIDE THE DRAWING %.2f, in %u frames; at work until %.2f after the signal, waited %.2f (%.1f), %u times only before the next, %u times for nothing, the same held back again %u times, no room %u times; %.2f and %.2f for all of the drawing; what was held back %.2f (%.1f); the drawing itself %.2f\n",
            g_sum.frames, g_sum.early, g_sum.sooner, g_sum.animated, (double)g_sum.opens / n / 1e6, (double)g_sum.most_opens / 1e6, (double)g_sum.loop / n / 1e6, (double)g_sum.moves / n / 1e6, (double)g_sum.most_moves / 1e6, (double)g_sum.beside / n / 1e6, g_sum.met, (double)g_sum.begins / n / 1e6, (double)g_sum.waited / n / 1e6, (double)g_sum.most_waited / 1e6, g_sum.late, g_sum.wrong, g_sum.again, g_sum.full,
            (double)g_sum.recording / n / 1e6, (double)g_sum.drawing / n / 1e6, (double)g_sum.held / n / 1e6, (double)g_sum.most_held / 1e6, (double)g_sum.section / n / 1e6);
    for (int k = 0; k < 2; k++) if (g_way[k].n) {
        double at[STATIONS];
        for (int i = 0; i < STATIONS; i++) at[i] = (double)g_way[k].at[i] / g_way[k].n / 1e6;
        fprintf(stderr, "[overlap] %s 35 ms: %u frames; ms after the signal: groups opened %.1f, seen %.1f, GameThread goes on %.1f, sync %.1f, update %.1f, last job %.1f, system that waits %.1f, next signal %.1f\n",
                k ? "over" : "under", g_way[k].n, at[AT_OPENED], at[AT_SEEN], at[AT_EARLY], at[AT_SYNC], at[AT_UPDATE], at[AT_LAST], at[AT_MEETS], at[AT_SIGNAL]);
    }
    memset(g_way, 0, sizeof g_way);
    fprintf(stderr, "[overlap] waited for the physics and the scripts %u times, %.2f ms each (at most %.1f), and cleared %u groups while the drawing looked for what is seen; added by the update and kept for the drawing: %u physics, %u after it, %u for the scripts; groups not cleared by then: %u\n",
            g_sum.alone, g_sum.alone ? (double)g_sum.besides / g_sum.alone / 1e6 : 0., (double)g_sum.most_besides / 1e6, g_sum.helped, g_sum.added[0], g_sum.added[1], g_sum.added[2], g_sum.still_begun);
    memset(&g_sum, 0, offsetof(__typeof__(g_sum), signalled)), g_sum.besides = g_sum.most_besides = g_sum.loop = g_sum.beside = g_sum.moves = g_sum.most_moves = g_sum.section = g_sum.begins = g_sum.waited = g_sum.recording = g_sum.drawing = g_sum.opens = g_sum.held = g_sum.most_opens = g_sum.most_waited = g_sum.most_held = 0;
}

// For a game that stands still: where the waiting is, and the drawing's groups of jobs with how many jobs each still waits for.
static void tell_group(const char *name, const uint8_t *g) {
    if (!g) { fprintf(stderr, "[overlap] %s: none\n", name); return; }
    const uint32_t *w = (const uint32_t *)(const void *)g;
    const uint64_t *q = (const uint64_t *)(const void *)g;
    fprintf(stderr, "[overlap] %s %p: %d left, flags %x (1 in use, 2 begun, 4 closed, 8 done), +25c %u, +260 %x, queue %d, after it %llx %llx, before it %llx %llx\n", name, (const void *)g, (int)w[0], w[1],
            w[0x25c / 4], w[0x260 / 4], (int)w[0x264 / 4], (unsigned long long)q[0x250 / 8], (unsigned long long)q[0x258 / 8], (unsigned long long)q[0x268 / 8], (unsigned long long)q[0x270 / 8]);
}
void bg3_overlap_tell(void) {
    if (!g_ways) return;
    fprintf(stderr, "[overlap] now: what %d, step %d, n %d, first %d; opened %d, taken %d, as known %d, drawing %d, through %d, later %d, held %d, done %d, job %llx, ran %llx\n", g_now.what, g_now.step, g_now.n,
            g_now.first, g_opened, g_taken, g_as_known, g_drawing, g_through, g_later, g_holds, g_done, (unsigned long long)g_job, (unsigned long long)g_ran);
    static const struct { const char *name; uint64_t at; } of[] = {{"what was seen", SEEN}, {"last", 0x147d200c0}, {"animations", 0x147d200c8}, {"animations of the update", 0x147c09dc8}};
    for (int i = 0; i < 4; i++) tell_group(of[i].name, *(const uint8_t *const volatile *)(uintptr_t)(of[i].at + g_bg3_moved));
    unsigned char *of_views[BG3_VIEW_READERS];
    const int n = bg3_view_readers(of_views);
    for (int i = 0; i < n; i++) tell_group("a view's", (const uint8_t *)of_views[i]);
}

static const uint64_t CHARACTERS = 0x143736e70, ANIMATIONS = 0x145b0e1f0; // ecl::CharacterManager, ecl::AnimationUpdateSystem
int bg3_overlap_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_OVERLAP"), *until = getenv("BG3_OVERLAP_UNTIL"), *slower = getenv("BG3_OVERLAP_SLOWER");
    g_ways = e ? atoi(e) & (LATER | SOONER | ONLY_HOLDS | ANIMATED | HELPS) : 0, g_until[0] = CHARACTERS, g_until[1] = ANIMATIONS;
    g_slower = slower ? strtoull(slower, NULL, 10) * 1000000 : 0;
    if (g_slower) bg3_turns_begins = slows;
    if (until) { char *rest; g_until[0] = strtoull(until, &rest, 16), g_until[1] = *rest ? strtoull(rest + 1, NULL, 16) : 0; }
    if (!bg3_overlap_watch && !g_ways) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    enum { UPDATES, WAITS_AT, GROUP_AT, BEGINS_AT, FNS };
    static const uint64_t fn[FNS] = {UPDATE, WAITS, WAITS_GROUP, BEGINS};
    uint64_t at[PLACES], of[FNS], clock[READERS];
    uint32_t found = 0, readers = 0;
    for (uint32_t i = 0; i < fns; i++) {
        for (int k = 0; k < PLACES; k++) if (f[i].va == place[k].fn) at[k] = (uint64_t)f[i].off + place[k].at, found |= 1u << k;
        for (int k = 0; k < FNS; k++) if (f[i].va == fn[k]) of[k] = f[i].off, found |= 1u << (PLACES + k);
        for (int k = 0; k < READERS; k++) if (f[i].va == reader[k].fn) clock[k] = (uint64_t)f[i].off + reader[k].at, readers |= 1u << k;
    }
    int fits = found == (1u << (PLACES + FNS)) - 1 && of[UPDATES] + ISNT + 4 <= code_size && !memcmp(code + of[UPDATES] + ISNT, &ISNT_IS, 4);
    for (int k = 0; fits && k < PLACES; k++) fits = at[k] + 16 <= code_size && !memcmp(code + at[k], place[k].is, 16);
    fits = fits && readers == (1u << READERS) - 1;
    for (int k = 0; fits && k < READERS; k++) {
        const uint64_t is = CLOCK + reader[k].is + g_bg3_moved;
        fits = clock[k] + 8 <= code_size && !memcmp(code + clock[k], &is, 8);
    }
    if (!fits || at[LOOP] - place[LOOP].at + 0x450 > code_size) {
        fprintf(stderr, "[overlap] the game's code isn't what was expected; nothing is changed\n");
        g_ways = 0;
        return 0;
    }
    const uint64_t loop = at[LOOP] - place[LOOP].at;
    for (int k = 0; k < LITERALS; k++) memcpy(&bg3_overlap_on[PLACES + k], code + loop + literal[k], 8);
    bg3_overlap_on[PLACES + LITERALS] = runs_at + loop + literal[LITERALS];
    bg3_overlap_on[WAITS_FOR] = runs_at + of[GROUP_AT], g_threads_at = bg3_overlap_on[PLACES + 2], g_waits = runs_at + of[WAITS_AT], g_waits_group = runs_at + of[GROUP_AT], g_last_job = runs_at + at[LAST], g_begins = runs_at + of[BEGINS_AT];
    g_runs_held[HOLDS_SYNC] = runs_at + at[SYNC], g_runs_held[HOLDS_EFFECTS] = runs_at + at[EFFECTS], g_runs_held[HOLDS_QUEUE] = runs_at + at[QUEUE], g_runs_held[HOLDS_CALLS] = runs_at + at[CALLS_LEFT];
    for (int k = 0; k < PLACES; k++) {
        const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
        const uint64_t to = (uint64_t)(uintptr_t)(bg3_overlap_hooks + 1024 * k);
        memcpy(code + at[k], jump, 8), memcpy(code + at[k] + 8, &to, 8);
        bg3_overlap_on[k] = runs_at + at[k] + 16;
    }
    for (int k = 0; k < READERS && g_ways; k++) {
        const uint64_t copy = (uint64_t)(uintptr_t)(g_clock + reader[k].is);
        memcpy(code + clock[k], &copy, 8);
    }
    const uint32_t always = 0x14000000 /* b */ | ((CALLS - ISNT) / 4);
    memcpy(code + of[UPDATES] + ISNT, &always, 4);
    if (bg3_turns_on[TURNS_WORKER]) bg3_turns_on[TURNS_WORKER] = bg3_turns_on[TURNS_ISNT];
    fprintf(stderr, "[overlap] on\n");
    return 1;
}
