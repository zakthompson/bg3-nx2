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
// console. Only these rates, only if they lie in the range that the system names, and only if it then says that it has them.
enum { HANDHELD_CLOCKS = 3 };
static const uint32_t handheld_hz[HANDHELD_CLOCKS] = {1100800000, 561000000, 2133000000}; // processor, graphics chip, memory: as logged in handheld mode (1100, 561, 2133 MHz)
// The system's own docked rates. A crash leaves the memory at the handheld rate: the system sets only the other two again (log 157).
static const uint32_t docked_hz[HANDHELD_CLOCKS] = {998400000, 1007250000, 3200000000};
static inline int clock_in_range(const uint32_t *range, int n, uint32_t hz) { return n == 2 && range[0] <= hz && hz <= range[1]; }
static inline int clock_is(uint32_t is, uint32_t wanted) { return is && (is > wanted ? is - wanted : wanted - is) < 2000000; } // the chip has steps
// BG3_HANDHELD_CPU=<1200 or 1300>, with BG3_HANDHELD_CLOCKS: a processor a little faster than in handheld mode, for a measurement only (Zak,
// 2026-12-27). Nothing else is taken, and it is the chip's step below, never one above.
static inline uint32_t clock_processor(int mhz) { return mhz == 1200 ? 1190400000 : mhz == 1300 ? 1292800000 : handheld_hz[0]; }
// BG3_CPU_MHZ=<1200 or 1300>, the player's own choice in the launcher (Zak, 2026-12-29), in handheld mode only. Docked, BG3_DOCKED_MHZ=1523: always
// the highest rate that the system itself uses, on its loading screens (the same day). The system comes first: only from one of its two usual rates
// upwards. If it has another one, for heat or a low battery, that stays; and if it keeps taking ours back, it is over.
static const uint32_t clock_docked_most = 1523200000;
enum { CLOCK_TAKEN_BACK = 5 };              // times
#define CLOCK_TAKEN_WITHIN 60000000000ull   // ns
typedef struct {
    uint32_t set;      // the rate we have set; 0: none
    uint64_t since;    // ns: the first of the times below
    int taken, over;
} ClockChoice;
// The rate to set now; 0: none. `wanted`: for the mode it is in, 0: the system's. `active`: the world is shown, no loading mode, the game in front.
// `moved`: just docked or taken out. Ours never stays when it isn't wanted any more: above all not the docked one in somebody's hands.
static inline uint32_t clock_choice(ClockChoice *c, uint32_t wanted, uint32_t is, int active, int docked, int moved, uint64_t now) {
    if (!is) return 0;
    const int set = c->set != 0, ours = set && clock_is(is, c->set);
    if (!active || !wanted) return c->set = 0, ours ? (docked ? docked_hz : handheld_hz)[0] : 0;
    if (c->over || clock_is(is, wanted)) return 0;
    c->set = 0;
    if (!ours && !clock_is(is, handheld_hz[0]) && !clock_is(is, docked_hz[0])) return 0;
    if (set && !ours && !moved) {
        if (!c->taken || now - c->since > CLOCK_TAKEN_WITHIN) c->taken = 0, c->since = now;
        if (++c->taken >= CLOCK_TAKEN_BACK) return c->over = 1, 0;
    }
    return c->set = wanted;
}
// While the player waits for a loading screen (BG3_LOAD_CLOCKS=1), docked: the memory and the graphics chip at the dock's usual rates. The system's own
// loading mode puts the chip at 306 MHz, and only a moment after it was asked for, so this is looked at again each second (log 581).
// Never in handheld mode: with memory and graphics chip raised beside the loading mode the processor does only half as much, though the system still
// says 1523 MHz (logs 618 to 621: the same work took 505 to 515 ms, in twelve sessions without it 252 to 259). Only what is left of the dock is put back.
// what: 1 the graphics chip, 2 the memory. The rate to set now; 0: none, so also if the system has a higher one.
static inline uint32_t clock_load(int what, int docked, uint32_t is) {
    if (!is) return 0;
    if (!docked) return clock_is(is, docked_hz[what]) ? handheld_hz[what] : 0; // just taken out of the dock
    return is < docked_hz[what] && !clock_is(is, docked_hz[what]) ? docked_hz[what] : 0;
}
static inline uint32_t clock_load_end(int what, int docked, uint32_t is) { // the system sets its own again; what it leaves of ours is put back
    return !docked && clock_is(is, docked_hz[what]) ? handheld_hz[what] : 0;
}
// What to go back to: the rate found before, unless that was one we had left behind
static inline uint32_t clock_docked(int what, uint32_t found) { return clock_is(found, handheld_hz[what]) ? docked_hz[what] : found; }
#endif
