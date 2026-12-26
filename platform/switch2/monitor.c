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
#include <stdlib.h>
#include <switch.h>
#include <unistd.h>

extern volatile uint64_t bg3_frames_presented, bg3_world_frames, bg3_played_from;
void bg3_list_threads(void);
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
// The system's mode for loading screens: a faster CPU, but a graphics chip at 306 instead of 561 MHz. So it ends as soon as the
// world is drawn, and begins again when that has been gone for 2 s while much is read. BG3_FAST_LOAD=0 leaves it out.
static int g_fast_load, g_may_fast_load;
static void fast_load(int on) {
    Result rc = appletSetCpuBoostMode(on ? ApmCpuBoostMode_FastLoad : ApmCpuBoostMode_Normal);
    fprintf(stderr, "[monitor] fast loading %s at frame %llu: 0x%x\n", on ? "on" : "off", (unsigned long long)bg3_frames_presented, rc);
    g_fast_load = on;
}
static void fast_load_check(void) { // every 100 ms
    static uint64_t world, read;
    static int with, without;
    const uint64_t now = bg3_world_frames;
    if (now != world) with++, without = 0, read = archive_bytes_read();
    else with = 0, without++;
    world = now;
    if (g_fast_load && with >= 3) fast_load(0);
    else if (!g_fast_load && g_may_fast_load && without >= 20 && archive_bytes_read() - read > 16 << 20) fast_load(1);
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
void switch2_clock_end(void) { // also after a crash, so it doesn't wait for a lock for ever
    int locked = 0;
    for (int i = 0; i < 20 && !(locked = mutexTryLock(&g_clock_lock)); i++) svcSleepThread(10000000);
    g_plan.over = 1;
    cpu_clock(0);
    if (locked) mutexUnlock(&g_clock_lock);
}
static void monitor(void *unused) {
    (void)unused;
    const char *want = getenv("BG3_FAST_LOAD");
    g_may_fast_load = !want || atoi(want);
    fprintf(stderr, "[monitor] at the start: CPU %u, GPU %u, memory %u MHz\n", mhz(PcvModuleId_CpuBus), mhz(PcvModuleId_GPU), mhz(PcvModuleId_EMC));
    if (g_may_fast_load) fast_load(1);
    enum { EVERY = 15, CORES = 8 };
    uint64_t frames = 0, idle[CORES] = {0}, then = os_monotonic_ns();
    int lists = 0;
    for (;;) {
        for (int i = 0; i < EVERY * 10; i++) os_sleep_ns(100000000), fast_load_check(), clock_check();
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
        fprintf(stderr, "[monitor] %.0f s: %.1f fps, %llu MiB free, cores busy:%s; CPU %u, GPU %u, memory %u MHz; %s\n", (double)now / 1e9,
                (double)(shown - frames) / seconds, (unsigned long long)os_free_memory() >> 20, busy, mhz(PcvModuleId_CpuBus),
                mhz(PcvModuleId_GPU), mhz(PcvModuleId_EMC), appletGetOperationMode() == AppletOperationMode_Console ? "docked" : "handheld");
        // Pieces, pages, the game's image and all requests of 1 MiB and more, so also the archives' cache, are cut from blocks; the rest is in the console's heap.
        const size_t taken = os_total_memory() - os_free_memory(), region = blocks_taken(), blocks = region - blocks_unused(), cache = archive_cache_taken();
        fprintf(stderr, "[monitor] memory, MiB: %zu taken = %zu of %zu in blocks (pieces %zu of %zu of addresses, small pages %zu, archives %zu) + %zd others; graphics %zu; outside the blocks %zd free; in the blocks: largest free piece %zu, room for %zu in the game's pieces\n",
                taken >> 20, blocks >> 20, region >> 20, pieces_taken() >> 20, pieces_reserved() >> 20, pages_taken() >> 20, cache >> 20,
                ((ssize_t)taken - (ssize_t)blocks) / (1 << 20), (size_t)bg3_graphics_memory() >> 20,
                (ssize_t)(os_free_memory() - blocks_unused()) >> 20, blocks_largest() >> 20, blocks_room(PIECE) * (PIECE >> 20));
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
