// BG3_PASS_TIME=<name>: how long the pass that draws depth only and that of the picture take to record, for each draw. Everything in the drawing waits for
// these two in the end, but the time of a whole job depends most of all on how much there is to draw. Apart for the turns in which BG3_AB=<name>
// is on and off. Every 300 frames a line for each pass, and what all of them so far come to.
#include "pass_time.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct { uint64_t ns, draws; uint32_t passes; } Sum;
static Sum g_sum[2][2]; // [pass][off]
static _Thread_local struct { int kind, off; uint32_t draws; uint64_t since; } t_pass; // a pass is recorded by one thread
static const char *name(void) {
    static const char *is;
    static int asked;
    if (!__atomic_load_n(&asked, __ATOMIC_ACQUIRE)) {
        const char *e = getenv("BG3_PASS_TIME");
        __atomic_store_n(&is, e && *e ? e : NULL, __ATOMIC_RELAXED), __atomic_store_n(&asked, 1, __ATOMIC_RELEASE);
    }
    return __atomic_load_n(&is, __ATOMIC_RELAXED);
}
void bg3_pass_begins(int kind) {
    t_pass.kind = kind && name() ? kind : 0;
    if (t_pass.kind) t_pass.off = bg3_ab_off(name()), t_pass.draws = 0, t_pass.since = os_monotonic_ns();
}
void bg3_pass_draw(void) { t_pass.draws++; }
void bg3_pass_ends(void) {
    if (!t_pass.kind) return;
    Sum *s = &g_sum[t_pass.kind - 1][t_pass.off];
    __atomic_fetch_add(&s->ns, os_monotonic_ns() - t_pass.since, __ATOMIC_RELAXED), __atomic_fetch_add(&s->draws, t_pass.draws, __ATOMIC_RELAXED), __atomic_fetch_add(&s->passes, 1, __ATOMIC_RELAXED);
    t_pass.kind = 0;
}
void bg3_pass_frame(void) {
    static uint32_t frames;
    if (!name() || ++frames % 300) return;
    for (int p = 0; p < 2; p++) {
        double ns[2], draws[2];
        uint32_t n[2];
        for (int off = 0; off < 2; off++) {
            ns[off] = (double)__atomic_exchange_n(&g_sum[p][off].ns, 0, __ATOMIC_RELAXED), draws[off] = (double)__atomic_exchange_n(&g_sum[p][off].draws, 0, __ATOMIC_RELAXED);
            n[off] = __atomic_exchange_n(&g_sum[p][off].passes, 0, __ATOMIC_RELAXED);
        }
        fprintf(stderr, "[pass] %s: on %u passes, %.0f draws each, %.1f ns a draw; off %u passes, %.0f draws each, %.1f ns a draw\n", p ? "picture" : "depth", n[0], draws[0] / (n[0] ? n[0] : 1),
                ns[0] / (draws[0] > 0 ? draws[0] : 1), n[1], draws[1] / (n[1] ? n[1] : 1), ns[1] / (draws[1] > 0 ? draws[1] : 1));
    }
}
