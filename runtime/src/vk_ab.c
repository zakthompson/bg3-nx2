// BG3_AB=<name>[+<name>…]:<seconds> switches what is named off and on again every few seconds while the game shows its world,
// and logs the frame times of both: from one frame that the graphics chip is done with to the next (vk_fps.c, so it needs
// BG3_SHOW_FPS=1). Without BG3_AB it logs those of all frames. Two starts of the game are never quite alike, and what somebody
// saw in the first is hard to compare with the second. The turns are on, off, off, on, so that what changes slowly weighs the
// same for both.
//
// That isn't enough when a test walks the same way each time: the same turns then meet the same places in every run, and one side came out
// 5 points better at frames over 35 ms with nothing compared (logs 220 to 231). BG3_AB_SWAP=1 makes every turn the other one. A result
// counts only from as many runs with it as without.
#include "vk_ab.h"
#include <stdint.h>
//
// BG3_AB=<name>/<name>[/…]:<seconds> measures several at once, up to 16: in every turn each is on or off by chance, and in the next each
// the other way round, so that what changes slowly cancels out. Every turn gets a line in the log; tools/ab_many.py tells what each
// of them brings by itself.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint32_t bg3_chip_us(uint32_t *n); // chip_time.c
extern volatile uint64_t bg3_played_from; // pad.c
enum { BINS = 1000, SETTLE = 600 }; // of 0.25 ms; ms after a change that don't count
typedef struct { unsigned bin[BINS], n, turns; double sum, chip; } Side; // chip: what the graphics chip worked on these frames, where it is measured (chip_time.c)
static Side g_side[2];
static char g_names[200];
static double g_turn_ms;
static uint32_t g_many, g_many_off; // how many are measured at once, and a bit for each that is off now
static int g_swap; // every turn the other way round
static int g_off, g_on = -1, g_only; // g_only: nothing to compare, only to count

static int on(void) {
    int v = __atomic_load_n(&g_on, __ATOMIC_ACQUIRE);
    if (v >= 0) return v;
    const char *e = getenv("BG3_AB"), *s = e ? strchr(e, ':') : NULL;
    if (s && s - e < (long)sizeof g_names - 2 && atof(s + 1) >= 2) {
        snprintf(g_names, sizeof g_names, "+%.*s+", (int)(s - e), e);
        g_turn_ms = atof(s + 1) * 1000;
        for (char *c = g_names; *c; c++) if (*c == '/') *c = '+', g_many += g_many ? 1 : 2;
        if (g_many > 16) g_many = 0, g_only = 1;
    } else snprintf(g_names, sizeof g_names, "+frames+"), g_turn_ms = 10000, g_only = 1;
    const char *w = getenv("BG3_AB_SWAP");
    g_swap = w && atoi(w) == 1 && !g_only;
    if (g_swap && g_many) __atomic_store_n(&g_many_off, (1u << g_many) - 1, __ATOMIC_RELAXED);
    else if (g_swap) __atomic_store_n(&g_off, 1, __ATOMIC_RELAXED);
    if (g_swap) fprintf(stderr, "[ab] the turns the other way round\n");
    __atomic_store_n(&g_on, v = g_turn_ms > 0, __ATOMIC_RELEASE);
    return v;
}
int bg3_ab_off(const char *name) {
    if (!on()) return 0;
    const uint32_t many_off = __atomic_load_n(&g_many_off, __ATOMIC_RELAXED);
    if (!many_off && !__atomic_load_n(&g_off, __ATOMIC_RELAXED)) return 0;
    char with[40];
    snprintf(with, sizeof with, "+%s+", name);
    const char *at = strstr(g_names, with);
    if (!at || !g_many) return at != NULL;
    uint32_t place = 0;
    for (const char *c = g_names; c < at; c++) place += *c == '+';
    return many_off >> place & 1;
}
int bg3_ab_side(void) { return __atomic_load_n(&g_off, __ATOMIC_RELAXED); }
static double part(const Side *s, double p) {
    unsigned seen = 0;
    for (int i = 0; i < BINS; i++) if ((seen += s->bin[i]) >= p * s->n) return (i + 1) * 0.25;
    return BINS * 0.25;
}
static void tell(void) {
    for (int off = 0; off < 2; off++) {
        const Side *s = &g_side[off];
        if (!s->n) continue;
        unsigned over = 0, far = 0;
        for (int i = 0; i < BINS; i++) over += i >= 140 ? s->bin[i] : 0, far += i >= 180 ? s->bin[i] : 0; // 35 and 45 ms
        fprintf(stderr, "[ab] %.*s %s: %u turns, %u frames, mean %.2f ms, half under %.1f, 95%% under %.1f, 99%% under %.1f; over 35 ms %.2f%%, over 45 ms %.2f%%; chip %.2f ms\n",
                (int)strlen(g_names) - 2, g_names + 1, g_only ? "all" : off ? "off" : "on ", s->turns, s->n, s->sum / s->n, part(s, 0.5), part(s, 0.95), part(s, 0.99), 100.0 * over / s->n, 100.0 * far / s->n, s->chip / s->n);
    }
}
void bg3_ab_frame(double ms, unsigned long long world) {
    static unsigned long long before, shown; // shown: frames with the world that were sent, and haven't been counted yet
    static double turn, settled;
    static int turns;
    if (!on()) return;
    // Two frames can be done before the next is sent. Both count, or the mean would be too high wherever short and long ones take turns.
    shown += world - before, before = world;
    if (shown > 4) shown = 4; // no more are ever under way
    if (!shown || !bg3_played_from || world < bg3_played_from + 30) return; // the world is also drawn behind the loading screen
    shown--;
    turn += ms, settled += ms;
    if (settled > SETTLE) {
        Side *s = &g_side[g_off];
        const int i = (int)(ms * 4);
        s->bin[i < 0 ? 0 : i < BINS ? i : BINS - 1]++, s->n++, s->sum += ms, s->chip += bg3_chip_us(NULL) / 1000.;
    }
    static double many_sum, many_chip;
    static unsigned many_n, many_over;
    if (g_many && settled > SETTLE) many_sum += ms, many_chip += bg3_chip_us(NULL) / 1000., many_n++, many_over += ms > 35;
    if (g_many && turn >= g_turn_ms) {
        static uint32_t chance = 0x9e3779b9;
        fprintf(stderr, "[many] %d off %x: %u frames, %.1f ms, %u over 35 ms, chip %.1f ms;%s\n", turns, g_many_off, many_n, many_sum, many_over, many_chip, g_names);
        chance ^= chance << 13, chance ^= chance >> 17, chance ^= chance << 5;
        const uint32_t all = (1u << g_many) - 1, next = turns++ % 2 ? (chance >> 7 ^ (g_swap ? all : 0)) & all : ~g_many_off & all;
        __atomic_store_n(&g_many_off, next, __ATOMIC_RELAXED);
        turn = settled = many_sum = many_chip = 0, many_n = many_over = 0;
        return;
    }
    if (g_many || turn < g_turn_ms) return;
    g_side[g_off].turns++, turn = 0;
    const int now = (++turns + 1) / 2 % 2 ^ g_swap; // 0 1 1 0 0 1 1 0 …
    if (g_only) {
        if (turns % 2 == 0) tell();
        return;
    }
    if (now != g_off) settled = 0;
    __atomic_store_n(&g_off, now, __ATOMIC_RELAXED);
    if (turns % 2 == 0) tell();
}
