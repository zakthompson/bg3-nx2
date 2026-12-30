// The faster processor clock ends by itself, and never goes beyond the system's own rate.
#include "../platform/os/clock_plan.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    const uint64_t s = 1000000000;
    ClockPlan p = {0};
    assert(!clock_plan(&p, 300, 1 * s, 1, 1, 1)); // the system's rate isn't known yet
    p.fast = 1523000000;
    assert(!clock_plan(&p, 0, 1 * s, 1, 1, 1));   // not asked for
    assert(!clock_plan(&p, 300, 1 * s, 1, 0, 1)); // still loading
    assert(!clock_plan(&p, 300, 1 * s, 0, 1, 1)); // handheld
    assert(!p.first && !p.over);
    assert(clock_plan(&p, 300, 10 * s, 1, 1, 1) && p.first == 10 * s);
    assert(!clock_plan(&p, 300, 40 * s, 1, 1, 0)); // the other turn
    assert(clock_plan(&p, 300, 309 * s, 1, 1, 1));
    assert(!clock_plan(&p, 300, 310 * s, 1, 1, 1) && p.over);
    assert(!clock_plan(&p, 300, 311 * s, 1, 1, 1));
    p = (ClockPlan){.fast = 1523000000};
    assert(clock_plan(&p, 9999, 1 * s, 1, 1, 1) && !clock_plan(&p, 9999, 301 * s, 1, 1, 1)); // five minutes at most
    p = (ClockPlan){.fast = 1523000000};
    assert(clock_plan(&p, 300, 1 * s, 1, 1, 1) && !clock_plan(&p, 300, 2 * s, 0, 1, 1) && !clock_plan(&p, 300, 3 * s, 1, 1, 1)); // undocked: over
    p = (ClockPlan){.fast = 1700000000};
    assert(!clock_plan(&p, 300, 1 * s, 1, 1, 1));
    const uint32_t range[] = {306000000, 1389750000}; // handheld clocks: only within the system's range, and only if it has them then
    assert(clock_in_range(range, 2, 561000000) && !clock_in_range(range, 2, 204000000) && !clock_in_range(range, 2, 1400000000) && !clock_in_range(range, 0, 561000000));
    assert(clock_is(561000000, 561000000) && clock_is(2133333333, 2133000000) && !clock_is(1007250000, 561000000) && !clock_is(0, 561000000) && !clock_is(0, 1000000));
    assert(clock_processor(0) == handheld_hz[0] && clock_processor(1523) == handheld_hz[0] && clock_processor(1201) == handheld_hz[0]); // only the two that were agreed on
    assert(clock_processor(1200) <= 1200000000 && clock_processor(1200) > 1180000000 && clock_processor(1300) <= 1300000000 && clock_processor(1300) > 1280000000);
    // Going back: to what was there, but never to a handheld rate that a crashed run left behind
    assert(clock_docked(2, 3200000000u) == 3200000000u && clock_docked(2, 2133000000) == 3200000000u && clock_docked(2, 2132800000) == 3200000000u);
    assert(clock_docked(0, 998400000) == 998400000 && clock_docked(0, 1100800000) == 998400000 && clock_docked(1, 561000000) == 1007250000);
    // The player's choice in handheld mode, and the highest rate docked
    const uint32_t hand = 1100800000, dock = 998400000, high = clock_processor(1200), most = clock_docked_most;
    enum { HAND, DOCK };
    assert(most <= CLOCK_PLAN_MOST);
    ClockChoice c = {0};
    assert(!clock_choice(&c, 0, hand, 1, HAND, 0, s) && !clock_choice(&c, high, hand, 0, HAND, 0, s) && !clock_choice(&c, high, 0, 1, HAND, 0, s)); // not chosen, not playing, not known
    assert(clock_choice(&c, high, hand, 1, HAND, 0, s) == high && !clock_choice(&c, high, high, 1, HAND, 0, s));
    assert(clock_choice(&c, high, high, 0, HAND, 0, s) == hand && !clock_choice(&c, high, hand, 0, HAND, 0, s)); // loading or HOME: back, once
    // Docked and taken out while playing, whether the system sets its own rate then or leaves ours
    for (int own = 0; own < 2; own++) for (int chosen = 0; chosen < 2; chosen++) {
        const uint32_t w = chosen ? high : 0;
        c = (ClockChoice){0};
        uint32_t is = hand, to;
        if ((to = clock_choice(&c, w, is, 1, HAND, 1, s))) is = to;
        assert(is == (chosen ? high : hand));
        if (own) is = dock;
        if ((to = clock_choice(&c, most, is, 1, DOCK, 1, 2 * s))) is = to;
        assert(is == most && !clock_choice(&c, most, is, 1, DOCK, 0, 3 * s));
        if (own) is = hand;
        if ((to = clock_choice(&c, w, is, 1, HAND, 1, 4 * s))) is = to;
        assert(is == (chosen ? high : hand) && !c.taken); // never the docked rate in somebody's hands
        if ((to = clock_choice(&c, w, is, 0, HAND, 0, 5 * s))) is = to;
        assert(is == hand);
    }
    c = (ClockChoice){0};
    assert(clock_choice(&c, most, dock, 1, DOCK, 0, s) == most && clock_choice(&c, 0, most, 0, DOCK, 0, 0) == dock); // the end of the program
    assert(!clock_choice(&c, most, most, 1, DOCK, 0, s) && !clock_choice(&c, 0, most, 0, DOCK, 0, s)); // the loading mode's isn't ours to take back
    c = (ClockChoice){0};
    assert(clock_choice(&c, high, hand, 1, HAND, 0, s) == high && !clock_choice(&c, high, 800000000, 1, HAND, 0, s) && !clock_choice(&c, high, 1523000000, 1, HAND, 0, s)); // slowed down, or faster already
    assert(!clock_choice(&c, high, 800000000, 0, HAND, 0, s)); // and that isn't ours to take back
    c = (ClockChoice){0};
    assert(clock_choice(&c, most, dock, 1, DOCK, 0, s) == most && !clock_choice(&c, most, 800000000, 1, DOCK, 0, s)); // too hot: the system's rate stays
    c = (ClockChoice){0};
    assert(clock_choice(&c, high, hand, 1, HAND, 0, s) == high);
    for (int i = 1; i < CLOCK_TAKEN_BACK; i++) assert(clock_choice(&c, high, hand, 1, HAND, 0, i * s) == high);
    assert(!clock_choice(&c, high, hand, 1, HAND, 0, 9 * s) && c.over && !clock_choice(&c, high, hand, 1, HAND, 0, 999 * s)); // the system insists
    c = (ClockChoice){0};
    for (int i = 0; i < 50; i++) assert(clock_choice(&c, high, hand, 1, HAND, 0, (uint64_t)i * 30 * s) == high); // now and then is no insisting
    // Loading screens: the graphics chip at the usual rate of the mode, the memory as in the dock.
    assert(clock_load(1, DOCK, 306000000) == 1007250000 && !clock_load(1, DOCK, 1007000000) && !clock_load(1, DOCK, 1200000000) && clock_load(2, DOCK, 2133000000) == 3200000000u && !clock_load(2, DOCK, 3200000000u));
    assert(!clock_load(1, HAND, 306000000) && !clock_load(1, HAND, 561000000) && !clock_load(1, HAND, 768000000) && !clock_load(2, HAND, 2133000000) && !clock_load(1, HAND, 0)); // nothing is raised in handheld mode
    assert(clock_load(1, HAND, 1007250000) == 561000000 && clock_load(2, HAND, 3200000000u) == 2133000000); // just taken out of the dock
    assert(clock_load_end(2, HAND, 3200000000u) == 2133000000 && !clock_load_end(2, DOCK, 3200000000u) && !clock_load_end(1, HAND, 561000000) && clock_load_end(1, HAND, 1007250000) == 561000000 && !clock_load_end(2, HAND, 0));
    puts("ok");
}
