// When the processor may run faster than the system lets it, for a measurement (BG3_CPU_TEST=<seconds>; platform/switch2/monitor.c).
// Only at the rate that the system itself uses for loading screens, only docked, only while the game is played, and never
// again once the seconds since the first time are over or the console was undocked.
#ifndef BG3_CLOCK_PLAN_H
#define BG3_CLOCK_PLAN_H
#include <stdint.h>
enum { CLOCK_PLAN_LONGEST = 300, CLOCK_PLAN_MOST = 1530000000 }; // s, Hz
typedef struct {
    uint32_t fast;  // the rate seen while the system's loading mode was on; 0: not seen
    uint64_t first; // ns, when it was raised for the first time; 0: not yet
    int over;
} ClockPlan;
static inline int clock_plan(ClockPlan *p, unsigned seconds, uint64_t now, int docked, int playing, int turn) {
    if (seconds > CLOCK_PLAN_LONGEST) seconds = CLOCK_PLAN_LONGEST;
    if (!seconds || !p->fast || p->fast > CLOCK_PLAN_MOST) return 0;
    if (p->first && (!docked || now - p->first >= seconds * 1000000000ull)) p->over = 1;
    if (p->over || !docked || !playing || !turn) return 0;
    if (!p->first) p->first = now;
    return 1;
}

// BG3_HANDHELD_CLOCKS=1: docked, but with the clocks of handheld mode, to see how the game would run there without anybody holding the
// console. Only rates that the system lists itself, and no others than these.
enum { HANDHELD_CLOCKS = 3 };
static const uint32_t handheld_mhz[HANDHELD_CLOCKS] = {1100, 561, 2133}; // processor, graphics chip, memory, as logged in handheld mode
static inline uint32_t clock_listed(const uint32_t *rates, int n, uint32_t mhz) { // 0: the system doesn't have it
    for (int i = 0; i < n; i++) if (rates[i] / 1000000 == mhz) return rates[i];
    return 0;
}
#endif
