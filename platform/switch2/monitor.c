// Says every 15 s how things are: frames, memory, clocks and how busy each core is. If the game stops showing frames, it
// lists what every thread is doing.
#include "switch2.h"
#include "../os/blocks.h"
#include "../os/pages.h"
#include "../os/pieces.h"
#include "../os/archive_cache.h"
#include "../os/clock_plan.h"
#include "../../runtime/src/vk_ab.h"
#include "../os/os.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <switch.h>
#include <unistd.h>

extern volatile uint64_t bg3_frames_presented, bg3_world_frames, bg3_played_from;
void bg3_list_threads(void);
int bg3_loading(void); // load_state.c
int bg3_load_state(void);
uint64_t bg3_graphics_memory(void);
void switch2_heap_report(char *out, size_t room);

static u32 hertz(PcvModuleId what) {
    static int ready;
    if (!ready) ready = R_SUCCEEDED(clkrstInitialize()) ? 1 : -1;
    ClkrstSession s;
    u32 hz = 0;
    if (ready < 0 || R_FAILED(clkrstOpenSession(&s, what, 3))) return 0;
    clkrstGetClockRate(&s, &hz);
    clkrstCloseSession(&s);
    return hz;
}
static u32 mhz(PcvModuleId what) { return hertz(what) / 1000000; }
// The system's mode for loading screens: a faster CPU, but a graphics chip at 306 instead of 561 MHz. It lasts as long as the player waits for a loading
// screen, and for the first 5 s of the world after it. Drawing alone is no sign of that: the game draws the title's world and the level for up to 20 s
// behind the loading screen (log 578: the mode was over 17 s too early). It also begins when no world has been drawn for 2 s while much is read.
// The last part, the wait at 100 % (PrepareRunning), is over when pieces of the picture have been complete for some pictures, and the chip draws only 19 a second
// at 306 MHz (50 ms each, log 624: 21.3 s; 57 a second at 1007 MHz, log 625: 12.8 s). So in handheld mode the loading mode ends where that wait begins.
// BG3_FAST_LOAD=0 leaves it out. BG3_LOAD_CLOCKS=1: docked, memory and graphics chip faster as well, see clock_load().
static int g_fast_load, g_may_fast_load;
static Result set_clock(PcvModuleId what, u32 hz);
static int is_docked(void) { return appletGetOperationMode() == AppletOperationMode_Console; }
static int load_clocks_wanted(void) {
    const char *e = getenv("BG3_LOAD_CLOCKS");
    return e && *e == '1';
}
static void load_clocks(int on) { // 1: the mode begins, -1: is it still so, 0: over
    static const PcvModuleId module[] = {0, PcvModuleId_GPU, PcvModuleId_EMC};
    static unsigned said, times;
    if (!load_clocks_wanted()) return;
    if (on > 0) times = 0;
    if (on < 0 && times > CLOCK_TAKEN_BACK * 2) return; // the system insists on its own, for heat perhaps
    const int docked = is_docked();
    for (int i = 1; i < 3; i++) {
        const u32 is = hertz(module[i]), to = on ? clock_load(i, docked, is) : clock_load_end(i, docked, is);
        if (!to) continue;
        const Result rc = set_clock(module[i], to);
        times++;
        if (said++ < 40) fprintf(stderr, "[clock] while loading, %s: %s %u to %u MHz: 0x%x\n", on ? "faster" : "back", i == 1 ? "graphics" : "memory", is / 1000000, to / 1000000, rc);
    }
}
static void fast_load(int on) {
    Result rc = appletSetCpuBoostMode(on ? ApmCpuBoostMode_FastLoad : ApmCpuBoostMode_Normal);
    fprintf(stderr, "[monitor] fast loading %s at frame %llu: 0x%x\n", on ? "on" : "off", (unsigned long long)bg3_frames_presented, rc);
    load_clocks(on);
    g_fast_load = on;
}
static int last_wait(void) { return bg3_load_state() == 17 && !(load_clocks_wanted() && is_docked()); }
static void fast_load_check(void) { // every 100 ms
    static uint64_t world, read;
    static int with, without, calls;
    const uint64_t now = bg3_world_frames;
    const int last = last_wait(), loading = bg3_loading() && !last;
    if (now != world && !loading) with++, without = 0, read = archive_bytes_read();
    else with = 0, without++;
    world = now;
    if (last) { if (g_fast_load) fast_load(0); }
    else if (g_fast_load && with >= (load_clocks_wanted() && is_docked() ? 50 : 3)) fast_load(0); // much is still loaded behind the first pictures; with the usual graphics rate, so only docked, it can go on for a while
    else if (!g_fast_load && g_may_fast_load && (loading || (without >= 20 && archive_bytes_read() - read > 16 << 20))) fast_load(1);
    else if (g_fast_load && ++calls % 10 == 0) load_clocks(-1);
}
// BG3_CPU_TEST=<seconds>, 300 at most: the processor at the rate of that mode, but the graphics chip as it is, to measure what
// it would bring. Uses more power than the system plans for, so it is no way to play: see clock_plan.h for its limits.
// BG3_AB=clock:<s> takes turns with the normal rate.
static ClockPlan g_plan;
static Mutex g_clock_lock;
static u32 g_clock_before; // the rate to go back to; 0: not raised
static Result set_cpu(u32 hz) {
    ClkrstSession s;
    Result rc = clkrstOpenSession(&s, PcvModuleId_CpuBus, 3);
    if (R_FAILED(rc)) return rc;
    rc = clkrstSetClockRate(&s, hz);
    clkrstCloseSession(&s);
    return rc;
}
static void cpu_clock(int raise) { // with the lock held
    if (raise == !!g_clock_before) return;
    const u32 before = hertz(PcvModuleId_CpuBus), to = raise ? g_plan.fast : g_clock_before;
    if (raise && (!before || before >= to)) return;
    if (raise) g_clock_before = before;
    Result rc = set_cpu(to);
    u32 now = hertz(PcvModuleId_CpuBus);
    if (!raise) {
        if (now != to) { // the system sets all clocks again when its loading mode ends
            appletSetCpuBoostMode(ApmCpuBoostMode_FastLoad), appletSetCpuBoostMode(ApmCpuBoostMode_Normal);
            now = hertz(PcvModuleId_CpuBus);
        }
        g_clock_before = 0;
    }
    fprintf(stderr, "[clock] processor %s, %u to %u Hz: 0x%x; now CPU %u, GPU %u, memory %u MHz\n", raise ? "faster" : "back to normal", before, to, rc,
            now / 1000000, mhz(PcvModuleId_GPU), mhz(PcvModuleId_EMC));
    if (raise && now != to) g_plan.over = 1; // refused; the next check goes back
}
static void clock_check(void) { // every 100 ms
    static unsigned seconds, calls;
    if (!calls++) seconds = getenv("BG3_CPU_TEST") ? (unsigned)atoi(getenv("BG3_CPU_TEST")) : 0;
    if (!seconds) return;
    if (g_fast_load && !g_plan.fast && calls % 10 == 0) {
        g_plan.fast = hertz(PcvModuleId_CpuBus);
        fprintf(stderr, "[clock] the system's loading mode has the processor at %u Hz\n", g_plan.fast);
    }
    const int playing = bg3_played_from && bg3_world_frames >= bg3_played_from && !g_fast_load;
    mutexLock(&g_clock_lock);
    const int over = g_plan.over;
    cpu_clock(clock_plan(&g_plan, seconds, os_monotonic_ns(), appletGetOperationMode() == AppletOperationMode_Console, playing, !bg3_ab_off("clock")));
    if (g_plan.over && !over) fprintf(stderr, "[clock] over: stays at the normal rate from here on\n");
    mutexUnlock(&g_clock_lock);
}
// BG3_HANDHELD_CLOCKS=1, see clock_plan.h. The system sets its own rates again now and then (after its loading mode, for one), so
// this looks every second. When the console is taken out of the dock it is over: then the system has the right ones.
static struct { u32 before[HANDHELD_CLOCKS]; int set, over; unsigned again; } g_hand;
static const PcvModuleId hand_module[HANDHELD_CLOCKS] = {PcvModuleId_CpuBus, PcvModuleId_GPU, PcvModuleId_EMC};
static Result set_clock(PcvModuleId what, u32 hz) {
    ClkrstSession s;
    Result rc = clkrstOpenSession(&s, what, 3);
    if (R_FAILED(rc)) return rc;
    rc = clkrstSetClockRate(&s, hz);
    clkrstCloseSession(&s);
    return rc;
}
static int allowed(PcvModuleId what, u32 hz) {
    ClkrstSession s;
    u32 range[2] = {0};
    s32 n = 0;
    PcvClockRatesListType type = 0;
    if (R_FAILED(clkrstOpenSession(&s, what, 3))) return 0;
    const Result rc = clkrstGetPossibleClockRates(&s, range, 2, &type, &n);
    clkrstCloseSession(&s);
    fprintf(stderr, "[clock] module %x: 0x%x, kind %d, %u to %u Hz, now %u, wanted %u\n", (unsigned)what, rc, (int)type, range[0], range[1], hertz(what), hz);
    return R_SUCCEEDED(rc) && type == PcvClockRatesListType_Range && clock_in_range(range, n, hz);
}
static void hand_back(void) { // with the lock held
    if (!g_hand.set) return;
    g_hand.set = 0;
    if (appletGetOperationMode() != AppletOperationMode_Console) return;
    int wrong = 0;
    for (int i = 0; i < HANDHELD_CLOCKS; i++) set_clock(hand_module[i], g_hand.before[i]);
    for (int i = 0; i < HANDHELD_CLOCKS; i++) wrong += !clock_is(hertz(hand_module[i]), g_hand.before[i]);
    if (wrong) appletSetCpuBoostMode(ApmCpuBoostMode_FastLoad), appletSetCpuBoostMode(ApmCpuBoostMode_Normal); // the system sets all of them again
    fprintf(stderr, "[clock] docked clocks again: CPU %u, GPU %u, memory %u MHz\n", mhz(PcvModuleId_CpuBus), mhz(PcvModuleId_GPU), mhz(PcvModuleId_EMC));
}
static void hand_repair(void) { // at the start: did a run that crashed leave the memory at the handheld rate?
    if (appletGetOperationMode() != AppletOperationMode_Console) return;
    if (!clock_is(hertz(PcvModuleId_EMC), handheld_hz[2]) || !clock_is(hertz(PcvModuleId_CpuBus), docked_hz[0]) || !clock_is(hertz(PcvModuleId_GPU), docked_hz[1])) return;
    if (!allowed(PcvModuleId_EMC, docked_hz[2])) return;
    const Result rc = set_clock(PcvModuleId_EMC, docked_hz[2]);
    fprintf(stderr, "[clock] the memory was still at a rate of an earlier run; put back: 0x%x, now %u MHz\n", rc, mhz(PcvModuleId_EMC));
}
static void hand_check(void) { // every 100 ms
    static unsigned calls;
    static int want = -1;
    if (want < 0) want = getenv("BG3_HANDHELD_CLOCKS") && atoi(getenv("BG3_HANDHELD_CLOCKS")) && !getenv("BG3_CPU_TEST");
    if (!want || ++calls % 10) return;
    static u32 hz[HANDHELD_CLOCKS];
    if (!hz[0]) {
        const char *cpu = getenv("BG3_HANDHELD_CPU");
        memcpy(hz, handheld_hz, sizeof hz), hz[0] = clock_processor(cpu ? atoi(cpu) : 0);
    }
    mutexLock(&g_clock_lock);
    if (!g_hand.over && appletGetOperationMode() != AppletOperationMode_Console) g_hand.over = 1, fprintf(stderr, "[clock] not docked: the system's own clocks\n");
    const int playing = ((bg3_played_from && bg3_world_frames >= bg3_played_from) || last_wait()) && !g_fast_load; // the wait at 100 % as in handheld mode, too
    if (!g_hand.over && playing) {
        if (!g_hand.before[0]) for (int i = 0; i < HANDHELD_CLOCKS; i++) {
            g_hand.before[i] = clock_docked(i, hertz(hand_module[i]));
            if (!allowed(hand_module[i], hz[i]) || !g_hand.before[i]) g_hand.over = 1;
        }
        int changed = 0;
        for (int i = 0; i < HANDHELD_CLOCKS && !g_hand.over; i++) {
            if (clock_is(hertz(hand_module[i]), hz[i])) continue;
            const Result rc = set_clock(hand_module[i], hz[i]);
            changed = g_hand.set = 1;
            if (R_FAILED(rc) || !clock_is(hertz(hand_module[i]), hz[i])) g_hand.over = 1, fprintf(stderr, "[clock] module %x refuses %u Hz: 0x%x, has %u\n", (unsigned)hand_module[i], hz[i], rc, hertz(hand_module[i]));
        }
        if (changed && (g_hand.again++ < 5 || g_hand.again % 100 == 0))
            fprintf(stderr, "[clock] handheld clocks set, time %u: CPU %u, GPU %u, memory %u MHz\n", g_hand.again, mhz(PcvModuleId_CpuBus), mhz(PcvModuleId_GPU), mhz(PcvModuleId_EMC));
        if (g_hand.over) hand_back(), fprintf(stderr, "[clock] NO HANDHELD CLOCKS in this run\n");
    }
    mutexUnlock(&g_clock_lock);
}
// BG3_CPU_MHZ in handheld mode and BG3_DOCKED_MHZ docked, see clock_plan.h. Not together with the clocks for measuring.
static ClockChoice g_choice;
static void choice_check(void) { // every 100 ms
    static unsigned calls, said;
    static int ready, docked = -1;
    static u32 wanted[2]; // in handheld mode, docked
    if (!ready) {
        ready = 1;
        const char *hand = getenv("BG3_CPU_MHZ"), *dock = getenv("BG3_DOCKED_MHZ"), *as_hand = getenv("BG3_HANDHELD_CLOCKS");
        if (!(as_hand && atoi(as_hand)) && !getenv("BG3_CPU_TEST")) {
            if (hand && (atoi(hand) == 1200 || atoi(hand) == 1300)) wanted[0] = clock_processor(atoi(hand));
            if (dock && atoi(dock) == 1523) wanted[1] = clock_docked_most;
        }
        for (int i = 0; i < 2; i++) if (wanted[i] && !allowed(PcvModuleId_CpuBus, wanted[i])) wanted[i] = 0;
    }
    if ((!wanted[0] && !wanted[1]) || ++calls % 10) return;
    const int dock = is_docked(), moved = dock != docked;
    docked = dock;
    const int active = bg3_played_from && bg3_world_frames >= bg3_played_from && !g_fast_load && appletGetFocusState() == AppletFocusState_InFocus;
    mutexLock(&g_clock_lock);
    const int over = g_choice.over;
    const u32 is = hertz(PcvModuleId_CpuBus), to = clock_choice(&g_choice, wanted[dock], is, active, dock, moved, os_monotonic_ns());
    if (to) {
        const Result rc = set_clock(PcvModuleId_CpuBus, to);
        const u32 now = hertz(PcvModuleId_CpuBus);
        if (g_choice.set && !clock_is(now, to)) g_choice.over = 1;
        if (said++ < 40) fprintf(stderr, "[clock] processor %u to %u MHz, %s: 0x%x; now CPU %u, GPU %u, memory %u MHz\n", is / 1000000, to / 1000000, dock ? "docked" : "in handheld mode", rc, now / 1000000, mhz(PcvModuleId_GPU), mhz(PcvModuleId_EMC));
    }
    if (g_choice.over && !over) fprintf(stderr, "[clock] the system wants its own rate: the choice is over for this run\n");
    mutexUnlock(&g_clock_lock);
}
// How warm it is, in the log. What this console has of these isn't documented, so whatever fails is left out from then on.
static void heat(char *out, size_t room) {
    static int ready;
    static TsSession part[2];
    static int has[3];
    if (!ready) {
        ready = 1;
        const Result ts = tsInitialize();
        Result rc[2] = {ts, ts};
        if (R_SUCCEEDED(ts)) rc[0] = tsOpenSession(&part[0], TsDeviceCode_LocationInternal), rc[1] = tsOpenSession(&part[1], TsDeviceCode_LocationExternal);
        const Result tc = tcInitialize();
        has[0] = R_SUCCEEDED(rc[0]), has[1] = R_SUCCEEDED(rc[1]), has[2] = R_SUCCEEDED(tc);
        fprintf(stderr, "[heat] board 0x%x, chip 0x%x, skin 0x%x\n", rc[0], rc[1], tc);
    }
    static const char *const name[] = {"board", "chip"};
    size_t n = 0;
    out[0] = 0;
    for (int i = 0; i < 2; i++) {
        float c = 0;
        if (has[i] && (has[i] = R_SUCCEEDED(tsSessionGetTemperature(&part[i], &c)))) n += (size_t)snprintf(out + n, room - n, " %s %.1f", name[i], (double)c);
    }
    s32 milli = 0;
    if (has[2] && (has[2] = R_SUCCEEDED(tcGetSkinTemperatureMilliC(&milli)))) snprintf(out + n, room - n, " skin %.1f", milli / 1000.0);
}
extern int bg3_render_docked; // render_size.c
void switch2_screen_check(void); // vulkan_switch2.c
static void docked_check(void) {
    static unsigned calls;
    if (calls++ % 10) return;
    if (bg3_frames_presented) switch2_screen_check();
    const int docked = appletGetOperationMode() == AppletOperationMode_Console && !g_hand.set;
    if (__atomic_exchange_n(&bg3_render_docked, docked, __ATOMIC_RELAXED) != docked) fprintf(stderr, "[render] sizes for %s\n", docked ? "docked" : "handheld mode");
}
void switch2_clock_end(void) { // also after a crash, so it doesn't wait for a lock for ever
    int locked = 0;
    for (int i = 0; i < 20 && !(locked = mutexTryLock(&g_clock_lock)); i++) svcSleepThread(10000000);
    g_plan.over = 1, g_hand.over = 1;
    cpu_clock(0), hand_back();
    const u32 usual = clock_choice(&g_choice, 0, hertz(PcvModuleId_CpuBus), 0, is_docked(), 0, 0);
    if (usual) set_clock(PcvModuleId_CpuBus, usual), fprintf(stderr, "[clock] the processor's usual rate again: %u MHz\n", mhz(PcvModuleId_CpuBus));
    g_choice.over = 1;
    if (locked) mutexUnlock(&g_clock_lock);
}
// What the processor really does, in MHz: a row of additions, each of which needs the one before, one per cycle. The system goes on naming the rate it was
// asked for even while the chip brakes (see clock_load). The best of five, about 0.1 ms each.
static unsigned really_mhz(void) {
    enum { ROUNDS = 20000, EACH = 8 };
    uint64_t best = UINT64_MAX;
    for (int i = 0; i < 5; i++) {
        uint64_t n = ROUNDS, x = 0;
        const uint64_t from = armGetSystemTick();
        __asm__ volatile("1: add %0, %0, #1\n add %0, %0, #3\n add %0, %0, #1\n add %0, %0, #3\n add %0, %0, #1\n add %0, %0, #3\n add %0, %0, #1\n add %0, %0, #3\n subs %1, %1, #1\n b.ne 1b\n" : "+r"(x), "+r"(n) : : "cc");
        const uint64_t took = armTicksToNs(armGetSystemTick() - from);
        if (took < best) best = took;
    }
    return best ? (unsigned)((uint64_t)ROUNDS * EACH * 1000 / best) : 0;
}
static void monitor(void *unused) {
    (void)unused;
    const char *want = getenv("BG3_FAST_LOAD");
    g_may_fast_load = !want || atoi(want);
    fprintf(stderr, "[monitor] at the start: CPU %u, GPU %u, memory %u MHz\n", mhz(PcvModuleId_CpuBus), mhz(PcvModuleId_GPU), mhz(PcvModuleId_EMC));
    hand_repair();
    if (g_may_fast_load) fast_load(1);
    enum { EVERY = 15, CORES = 8 };
    uint64_t frames = 0, idle[CORES] = {0}, then = os_monotonic_ns();
    int lists = 0;
    for (;;) {
        for (int i = 0; i < EVERY * 10; i++) os_sleep_ns(100000000), fast_load_check(), clock_check(), hand_check(), choice_check(), docked_check();
        uint64_t now = os_monotonic_ns(), shown = bg3_frames_presented;
        double seconds = (double)(now - then) / 1e9;
        char busy[CORES * 6 + 1] = "";
        int n = 0;
        for (int i = 0; i < CORES; i++) {
            uint64_t ticks;
            if (!switch2_core_idle(i, &ticks)) continue;
            if (idle[i]) {
                double b = 100 - (double)armTicksToNs(ticks - idle[i]) / 1e7 / seconds;
                n += snprintf(busy + n, sizeof busy - (size_t)n, " %.0f%%", b < 0 ? 0 : b);
            }
            idle[i] = ticks;
        }
        fprintf(stderr, "[monitor] %.0f s: %.1f fps, %llu MiB free, cores busy:%s; CPU %u, GPU %u, memory %u MHz; %s; CPU really %u MHz\n", (double)now / 1e9,
                (double)(shown - frames) / seconds, (unsigned long long)os_free_memory() >> 20, busy, mhz(PcvModuleId_CpuBus),
                mhz(PcvModuleId_GPU), mhz(PcvModuleId_EMC), appletGetOperationMode() == AppletOperationMode_Console ? "docked" : "handheld", really_mhz());
        // Pieces, pages, the game's image and all requests of 128 KiB and more, so also the archives' cache, are cut from blocks; the rest is in the console's heap.
        const size_t taken = os_total_memory() - os_free_memory(), region = blocks_taken(), blocks = region - blocks_unused(), cache = archive_cache_taken();
        fprintf(stderr, "[monitor] memory, MiB: %zu taken = %zu of %zu in blocks (pieces %zu of %zu of addresses, small pages %zu, archives %zu) + %zd others; graphics %zu; outside the blocks %zd free; in the blocks: largest free piece %zu, room for %zu in the game's pieces\n",
                taken >> 20, blocks >> 20, region >> 20, pieces_taken() >> 20, pieces_reserved() >> 20, pages_taken() >> 20, cache >> 20,
                ((ssize_t)taken - (ssize_t)blocks) / (1 << 20), (size_t)bg3_graphics_memory() >> 20,
                (ssize_t)(os_free_memory() - blocks_unused()) >> 20, blocks_largest() >> 20, blocks_room(PIECE) * (PIECE >> 20));
        char warm[80];
        heat(warm, sizeof warm);
        if (warm[0]) fprintf(stderr, "[monitor] degrees:%s\n", warm);
        uint32_t syncs, longest;
        switch2_log_syncs(&syncs, &longest);
        fprintf(stderr, "[monitor] log put onto the card %u times, the longest took %.1f ms\n", syncs, longest / 1000.0);
        static char heap[700];
        switch2_heap_report(heap, sizeof heap);
        fprintf(stderr, "[monitor] heap: %s\n", heap);
        char files[256];
        archive_report(files, sizeof files);
        fprintf(stderr, "[monitor] %s\n", files);
        char threads[400];
        switch2_busy_threads(threads, sizeof threads, shown > frames ? (double)(shown - frames) : 1);
        fprintf(stderr, "[monitor] %s\n", threads);
        if (shown == frames && lists++ < 4) bg3_list_threads();
        fflush(stderr);
        fsync(STDERR_FILENO);
        frames = shown, then = now;
    }
}
void switch2_start_monitor(void) { os_thread_start(monitor, NULL, 0x10000); }
