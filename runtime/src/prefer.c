// While the world is drawn all six cores have work, and all threads have the same priority: whoever holds up the frame has to queue
// for a core like everybody else, up to 10 ms at a time. The game means to put its High threads before those that load, but gives up
// on that at the start, as it can't set priorities the way it does on Linux.
//
//   BG3_PREFER=<name>[,<name>…]  lets these threads (GameThread, main, WT/High/WT_0) go first: one step above the others. With
//                                BG3_AB=prefer:<seconds> in turns with the same priority for all.
//
// Six threads that go first can keep everybody else from running, and where they wait in a loop for one of the others that never ends:
// that is suspected, not proven, for log 116, where the program stood still while the city was loading. So a thread like the others
// tells every few ms that it got a core, and a guard before all of them puts all threads on one step again when that stops, or when no
// picture comes: loading is the others' work.
//
// When no picture comes for 10 s, the guard writes down twice where all threads are (stuck.txt beside the log), then puts them on one
// step and looks again: pictures after that show that it was the priorities.
//   BG3_STUCK_TEST=<s>  writes that file once, so long after the first picture of the world, though nothing is wrong: to see that it works.
//   BG3_WATCH_FROM=<n>  writes it again and again from picture n on, 400 pictures long: for a crash that always comes at the same place. A fault
//                       ends the program at once, but what was written shortly before is there.
//   BG3_WATCH_BUSY=1    it only writes what is at work, in short: all of it takes so long that such a crash stayed away (log 205)
//   BG3_LOAD_CORES=<n>  the threads that load share so many cores while pictures come, and have all of them again as soon as the guard
//                       steps in. With BG3_AB=loading:<seconds> in turns with all cores. Only a test: does loading slow down the rest?
//   BG3_PREFER_GUARD=0  it only does that, and doesn't step in before: to find out what happens without it.
#include "prefer.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MS = 1000000, NO_CORE = 60, NO_PICTURE = 300, PAUSE = 250 }; // ms
extern volatile uint64_t bg3_frames_presented;
static uint32_t g_few; // how many cores for the threads that load; 0: all
static uint32_t g_beat, g_want, g_again; // of the thread like the others; whether they are to go first; count of when to name them again
static uint32_t g_no_core, g_no_picture, g_longest; // how often, and the longest time without a core in ms

static void tell(int on, int say) {
    for (const char *n = getenv("BG3_PREFER"); n && *n;) {
        char name[16];
        const size_t l = strcspn(n, ",");
        snprintf(name, sizeof name, "%.*s", (int)(l < 15 ? l : 15), n);
        const int threads = l ? os_thread_prefer(name, on) : 0;
        if (l && say) fprintf(stderr, "[prefer] %s: %d threads go %s\n", name, threads, on ? "first" : "with the others");
        n += l, n += *n == ',';
    }
}
static void loaders(uint32_t cores, int say) {
    static const char *const names[] = {"WT/Low/WT_0", "WT/Low/WT_1", "WT/Low/WT_2", "WT/Low/WT_3", "TextureStreamer"};
    int n = 0;
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) n += os_thread_cores(names[i], cores);
    if (say) fprintf(stderr, "[prefer] %d threads that load share %u cores\n", n, cores);
}
static int stuck(uint32_t no_picture) { // 1: nobody goes first any more, for good
    enum { FINE, ONCE, ALIKE, LOOKED, OVER };
    static int step;
    static const uint32_t at[LOOKED] = {10000, 12000, 20000};
    if (step != FINE && step != OVER && no_picture < 1000) {
        os_stuck_report(step == ONCE ? "pictures again, by itself" : "PICTURES AGAIN, with the same priority for all");
        step = step == ONCE ? FINE : OVER;
    } else if (step < LOOKED && no_picture >= at[step]) {
        os_stuck_report(step == FINE ? "no picture for 10 s" : step == ONCE ? "none for 12 s; now all threads get the same priority" : "none for 20 s, for 8 of them with the same priority for all");
        step++;
    }
    return step >= ALIKE;
}
// What the guard does each time, with what it sees: 1 if they go first now.
static int guard(uint64_t now, uint32_t beat, uint64_t pictures) {
    static uint64_t beat_at, picture_at, not_before, seen, last;
    static uint32_t beat_seen, again;
    static int on, said, only_watch = -1;
    if (only_watch < 0) only_watch = getenv("BG3_PREFER_GUARD") && !atoi(getenv("BG3_PREFER_GUARD"));
    if (last && now - last > 1000ull * MS) beat_at += now - last, picture_at += now - last; // the console slept, or its home screen was open
    last = now;
    if (beat != beat_seen || !beat_at) beat_seen = beat, beat_at = now;
    if (pictures != seen || !picture_at) seen = pictures, picture_at = now;
    const uint32_t core = (uint32_t)((now - beat_at) / MS), picture = (uint32_t)((now - picture_at) / MS);
    if (core > g_longest) g_longest = core;
    const int over = stuck(picture);
    if (!only_watch && (core > NO_CORE || picture > NO_PICTURE)) {
        if (on) core > NO_CORE ? g_no_core++ : g_no_picture++;
        not_before = now + (uint64_t)PAUSE * MS;
    }
    const uint32_t a = __atomic_load_n(&g_again, __ATOMIC_RELAXED);
    const int want = __atomic_load_n(&g_want, __ATOMIC_RELAXED) && !over && now >= not_before;
    if (want != on || (on && a != again)) tell(want, want && !said), said |= want; // now and then again: the game may have started another thread of that name
    static uint32_t few_now, few_again;
    static int few_said;
    const uint32_t few = want ? __atomic_load_n(&g_few, __ATOMIC_RELAXED) : 0;
    if (few != few_now || (few && few_again != a)) loaders(few, few && !few_said), few_said |= few != 0;
    few_now = few, few_again = a;
    again = a;
    return on = want;
}
static void like_the_others(void *arg) {
    (void)arg;
    for (;; os_sleep_ns(4 * MS)) __atomic_fetch_add(&g_beat, 1, __ATOMIC_RELAXED);
}
static void before_all(void *arg) {
    (void)arg;
    if (os_thread_ahead()) {
        fprintf(stderr, "[prefer] the guard can't go before the others, so nobody does\n");
        os_thread_exit();
    }
    const char *test = getenv("BG3_STUCK_TEST");
    uint64_t test_at = test && atoi(test) > 0 ? os_monotonic_ns() + (uint64_t)atoi(test) * 1000 * MS : 0;
    const char *from = getenv("BG3_WATCH_FROM");
    const uint64_t watch = from ? (uint64_t)atoi(from) : 0;
    const int busy = getenv("BG3_WATCH_BUSY") && atoi(getenv("BG3_WATCH_BUSY")) > 0;
    for (;; os_sleep_ns(10 * MS)) {
        const uint64_t pictures = __atomic_load_n(&bg3_frames_presented, __ATOMIC_RELAXED);
        if (watch && pictures >= watch && pictures < watch + 400) busy ? os_busy_report("watching") : os_stuck_report("watching");
        if (test_at && os_monotonic_ns() >= test_at) test_at = 0, os_stuck_report("only a test"), os_stuck_report("only a test, once more");
        guard(os_monotonic_ns(), __atomic_load_n(&g_beat, __ATOMIC_RELAXED), pictures);
    }
}
void bg3_prefer_frame(void) {
    static uint32_t frame;
    static int runs; // 1: both threads do, -1: they can't
    const char *names = getenv("BG3_PREFER");
    if (!names || !*names) return;
    if (!runs) runs = os_thread_start(like_the_others, NULL, 0x4000) || os_thread_start(before_all, NULL, 0x10000) ? -1 : 1;
    __atomic_store_n(&g_want, runs > 0 && !bg3_ab_off("prefer"), __ATOMIC_RELAXED);
    static int cores = -1;
    if (cores < 0) cores = getenv("BG3_LOAD_CORES") ? atoi(getenv("BG3_LOAD_CORES")) : 0;
    __atomic_store_n(&g_few, cores > 0 && !bg3_ab_off("loading") ? (uint32_t)cores : 0, __ATOMIC_RELAXED);
    if (++frame % 300) return;
    __atomic_fetch_add(&g_again, 1, __ATOMIC_RELAXED);
    fprintf(stderr, "[prefer] since the start: all alike again %u times as the others got no core, %u times as no picture came; the longest without a core %u ms\n",
            __atomic_load_n(&g_no_core, __ATOMIC_RELAXED), __atomic_load_n(&g_no_picture, __ATOMIC_RELAXED), __atomic_load_n(&g_longest, __ATOMIC_RELAXED));
}
