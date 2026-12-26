// BG3_HOLD_FIRST=1: of the drawing's jobs that GameThread waits for, those on the longest way go first. With BG3_AB=first:<seconds>
// in turns with the game's own order.
//
// Each view has a list of 17 groups of jobs, made by 1438edf80 and named here by their place in it. Each group starts when the ones
// before it are done, and GameThread goes on when 80 of all views is done, so it waits for all of them:
//
//     40 > 60 > 50 + 48 > 58 >  68                              + 70 > 78 + 00 > 80
//                            >  08 + 10 > 28 + 18 + 20 > 30 > 38 +
//
// A second view with a single short job starts after 78 of the first. In Act 3, 58 is done when the culling is, and then there is
// more ready than threads: 68 has about 15 jobs, 08 and 10 have three that record commands for the graphics chip, one of them the
// longest of all. But the game puts 68 in the first of the queues that its threads look into one after the other, and 08 to 20 in the second.
// So that longest job starts late and GameThread waits for it alone. This swaps the queues, and starts 08 to 20 before 68.
//
// This is done on the thread that draws, after a frame. That has waited for the job that lets GameThread go on, so for all these
// groups; a group that is still at work is left alone all the same.
// It only changes in which order free threads take jobs that are ready. What waits for what stays the same, and a thread that
// waits for a group and helps meanwhile looks into all queues up to that of the group.
#include "hold_first.h"
#include "vk_ab.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

extern uint64_t g_bg3_moved;
static const uint64_t LAST = 0x147d200c0; // where the game keeps the group with the job that lets GameThread go on
enum { FLAGS = 4, OPEN = 1, DONE = 0x10, BEFORE = 0x268, AFTER = 0x250, AFTER_N = 0x25c, QUEUE = 0x264, MOST = 4, ALL = 128 }; // in a group: those before it, up to a NULL; those after it; its queue
typedef unsigned char Group;

static Group *before(const Group *g, int i) {
    if (!g) return NULL;
    Group *const *of = (Group *const *)(const void *)(g + BEFORE);
    for (int k = 0; k < i; k++) if (!of[k]) return NULL;
    return of[i];
}
// Everything that has to be done before `g`, each once.
static int all_before(const Group *g, const Group **found, int n) {
    for (int i = 0; before(g, i); i++) {
        const Group *b = before(g, i);
        int k = 0;
        while (k < n && found[k] != b) k++;
        if (k == n && n < ALL) found[n++] = b, n = all_before(b, found, n);
    }
    return n;
}
void bg3_view_groups(void (*each)(Group *, unsigned, unsigned, int, void *), void *with) {
    const Group *last = *(Group *const volatile *)(uintptr_t)(LAST + g_bg3_moved), *found[ALL];
    const int n = all_before(last, found, 0);
    for (unsigned v = 0; v < MOST; v++) {
        Group *g80 = before(last, (int)v);
        if (!g80) return;
        Group *g78 = before(g80, 0), *g00 = before(g80, 1), *g68 = before(g78, 0), *g70 = before(g78, 1), *g38 = before(g78, 2);
        Group *g28 = before(g38, 0), *g30 = before(g38, 1), *g58 = before(g68, 0), *g50 = before(g58, 0), *g48 = before(g58, 1);
        Group *g60 = before(g50, 0), *g40 = before(g60, 0), *g[17] = {[0] = g00, [5] = g28, g30, g38, g40, g48, g50, g58, g60, g68, g70, g78, g80};
        if (!g00 || !g30 || !g48 || !g40 || before(g68, 1) || before(g58, 2)) continue; // something else
        Group *const *after = *(Group *const *const *)(const void *)(g58 + AFTER);
        const uint32_t afters = *(const uint32_t *)(const void *)(g58 + AFTER_N);
        for (uint32_t i = 0, place = 1; i < afters && place < 5; i++)
            if (after[i] != g68) g[place++] = after[i];
        for (unsigned i = 0; i < 17; i++) {
            int k = 0;
            while (k < n && found[k] != g[i]) k++;
            if (g[i]) each(g[i], v + 1, i * 8, k < n, with);
        }
    }
}

typedef struct { Group *of[MOST][17]; } Views;
static void keeps(Group *g, unsigned view, unsigned place, int holds, void *with) { if (holds) ((Views *)with)->of[view - 1][place / 8] = g; }
// The groups in which jobs read the level as it is (overlap.c), the first to end last: 58, 70 and 00 of each view. Of one that starts
// after 78 of another only 00. Returns how many, 0 if the views aren't as expected.
int bg3_view_readers(Group *to[BG3_VIEW_READERS]) {
    static const int its[3] = {0, 0x70 / 8, 0x58 / 8};
    Views v = {0};
    int n = 0;
    bg3_view_groups(keeps, &v);
    for (int i = 0; i < 3; i++) for (int k = 0; k < MOST; k++) {
        Group *const *g = v.of[k];
        if (!g[0x40 / 8]) continue;
        int later = 0;
        for (int j = 0; j < MOST; j++) for (int l = 0; before(g[0x40 / 8], l); l++) later |= j != k && before(g[0x40 / 8], l) == v.of[j][0x78 / 8];
        if (its[i] && later) continue;
        if (!g[its[i]]) return 0;
        to[n++] = g[its[i]];
    }
    return n;
}

static int g_state = -1; // 0: not asked for; 1: off just now; 2: on
typedef struct { Group *g58; int changed; } Change;
static int at_work(const Group *g) { // DONE comes after it has started those after it
    return (__atomic_load_n((const uint32_t *)(const void *)(g + FLAGS), __ATOMIC_ACQUIRE) & (OPEN | DONE)) == OPEN;
}
static void put(Group *g, unsigned view, unsigned place, int holds, void *with) {
    (void)view;
    Change *c = with;
    const int on = g_state == 2;
    volatile int *queue = (volatile int *)(void *)(g + QUEUE);
    if (!holds || *queue < 0 || *queue > 1 || at_work(g)) return;
    if (place >= 0x08 && place <= 0x20 && *queue != !on) *queue = !on, c->changed++;
    if (place == 0x68 && *queue != on) *queue = on, c->changed++;
    if (place == 0x58) c->g58 = g;
    if (place != 0x68 || !c->g58) return;
    // 68 to the end of those that start after 58, or back to the beginning
    Group **after = *(Group ***)(void *)(c->g58 + AFTER);
    const uint32_t n = *(const uint32_t *)(const void *)(c->g58 + AFTER_N);
    uint32_t i = 0;
    while (i < n && after[i] != g) i++;
    if (i == n) return;
    for (; on && i + 1 < n; i++) after[i] = after[i + 1], after[i + 1] = g;
    for (; !on && i; i--) after[i] = after[i - 1], after[i - 1] = g;
}
int bg3_hold_first_off(void) { return g_state != 2; }
void bg3_hold_first_frame(void) {
    static int told;
    if (g_state < 0) {
        const char *e = getenv("BG3_HOLD_FIRST");
        g_state = e && *e && *e != '0';
    }
    if (!g_state) return;
    g_state = bg3_ab_off("first") ? 1 : 2;
    Change c = {0};
    bg3_view_groups(put, &c); // in every frame, as a view may be new
    if (c.changed && !told) told = 1, fprintf(stderr, "[first] the longest way that GameThread waits for goes first: %d groups in other queues\n", c.changed);
}
