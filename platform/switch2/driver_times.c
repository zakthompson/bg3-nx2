// What the graphics driver did during a frame: its own totals, read and started again from zero for each frame.
#include "../os/os.h"
#include <ouncevk/profile.h>
#include <stdio.h>

void os_driver_times(char *text, size_t size) {
    static struct ouncevk_profile p; // only the thread that presents comes here
    if (!ouncevk_profile_read(&p, true) || !text || !size) {
        if (text && size) *text = 0;
        return;
    }
    int n = snprintf(text, size, " %llu batches, %llu flushes, %llu signals, %llu syncs, at the most %u in flight ever;", (unsigned long long)p.execs,
                     (unsigned long long)p.flushes, (unsigned long long)p.signals, (unsigned long long)p.syncs, p.peak_inflight_submissions);
    for (int i = 0; i < OUNCEVK_PROFILE_TIMER_COUNT && n > 0 && (size_t)n < size; i++)
        if (p.timers[i].count)
            n += snprintf(text + n, size - (size_t)n, " %s %llux %.1f (max %.1f)", ouncevk_profile_timer_name(i), (unsigned long long)p.timers[i].count,
                          (double)p.timers[i].total_us / 1000, (double)p.timers[i].max_us / 1000);
}
