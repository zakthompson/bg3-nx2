// Says every 15 s how things are: frames, memory, clocks and how busy each core is. If the game stops showing frames, it
// lists what every thread is doing.
#include "switch2.h"
#include "../os/archive_cache.h"
#include "../os/os.h"
#include <stdio.h>
#include <switch.h>
#include <unistd.h>

extern volatile uint64_t bg3_frames_presented;
void bg3_list_threads(void);

static u32 mhz(PcvModuleId what) {
    static int ready;
    if (!ready) ready = R_SUCCEEDED(clkrstInitialize()) ? 1 : -1;
    ClkrstSession s;
    u32 hz = 0;
    if (ready < 0 || R_FAILED(clkrstOpenSession(&s, what, 3))) return 0;
    clkrstGetClockRate(&s, &hz);
    clkrstCloseSession(&s);
    return hz / 1000000;
}
static void monitor(void *unused) {
    (void)unused;
    enum { EVERY = 15, CORES = 8 };
    uint64_t frames = 0, idle[CORES] = {0}, then = os_monotonic_ns();
    int lists = 0;
    for (;;) {
        os_sleep_ns(EVERY * 1000000000ull);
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
        char files[256];
        archive_report(files, sizeof files);
        fprintf(stderr, "[monitor] %s\n", files);
        if (shown == frames && lists++ < 4) bg3_list_threads();
        fflush(stderr);
        fsync(STDERR_FILENO);
        frames = shown, then = now;
    }
}
void switch2_start_monitor(void) { os_thread_start(monitor, NULL, 0x10000); }
