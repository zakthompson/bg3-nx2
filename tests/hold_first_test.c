// The order of the drawing's jobs: groups linked as the game links those of its views, and which queue each is in then.
#include "../runtime/src/hold_first.c"
#include <assert.h>
#include <string.h>

uint64_t g_bg3_moved;
static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "first") && g_off; }

typedef struct { Group g[0x300] __attribute__((aligned(16))); } One;
static One g_view[2][17], g_last, g_extra; // a view's by place / 8
static Group *g_after[2][17][8], *g_last_at;
static void link_(int v, int place, int queue, const int *earlier, int n) { // after the ones at these places
    Group *g = g_view[v][place / 8].g;
    memcpy(g + QUEUE, &queue, 4);
    Group **list = g_after[v][place / 8];
    memcpy(g + AFTER, &list, 8);
    for (int i = 0; i < n; i++) {
        Group *e = g_view[v][earlier[i] / 8].g;
        uint32_t *count = (uint32_t *)(void *)(e + AFTER_N);
        memcpy(g + BEFORE + 8 * i, &e, 8), g_after[v][earlier[i] / 8][(*count)++] = g;
    }
}
#define LINK(v, place, queue, ...) link_(v, place, queue, (const int[]){__VA_ARGS__}, (int)(sizeof((const int[]){__VA_ARGS__}) / sizeof(int)))
static int queue(int v, int place) { int q; memcpy(&q, g_view[v][place / 8].g + QUEUE, 4); return q; }
static void check(int v, int on) { // the queues, and that 68 starts last or first of those after 58
    for (int p = 0; p <= 0x80; p += 8) {
        const int later = p >= 0x08 && p <= 0x20;
        assert(queue(v, p) == (later ? !on : p == 0x68 ? on : p == 0 || p == 0x28 || p == 0x30 || p == 0x38 || p >= 0x70));
    }
    Group **after = g_after[v][0x58 / 8];
    for (int i = 0; i < 4; i++) assert(after[i + !on] == g_view[v][1 + i].g);
    assert(after[on ? 4 : 0] == g_view[v][0x68 / 8].g);
}
static unsigned g_seen, g_holding;
static void count(Group *g, unsigned view, unsigned place, int holds, void *with) {
    assert(with == &g_seen && view == g_seen / 17 + 1 && g == g_view[g_seen / 17][place / 8].g);
    g_seen++, g_holding += (unsigned)holds;
}

int main(void) {
    for (int v = 0; v < 2; v++) { // in the order of 1438edf80
        link_(v, 0x00, 1, NULL, 0), link_(v, 0x40, 0, NULL, 0), LINK(v, 0x60, 0, 0x40), link_(v, 0x48, 0, NULL, 0), LINK(v, 0x50, 0, 0x60);
        LINK(v, 0x58, 0, 0x50, 0x48), LINK(v, 0x68, 0, 0x58);
        for (int p = 0x08; p <= 0x20; p += 8) LINK(v, p, 1, 0x58);
        LINK(v, 0x28, 1, 0x08, 0x10), LINK(v, 0x30, 1, 0x18, 0x20), LINK(v, 0x38, 1, 0x28, 0x30), link_(v, 0x70, 1, NULL, 0);
        LINK(v, 0x78, 1, 0x68, 0x70, 0x38), LINK(v, 0x80, 1, 0x78, 0x00);
    }
    g_bg3_moved = (uint64_t)(uintptr_t)&g_last_at - LAST;
    bg3_hold_first_frame(); // nobody asked for it
    assert(bg3_hold_first_off());
    setenv("BG3_HOLD_FIRST", "1", 1), g_state = -1;
    bg3_hold_first_frame(); // the game hasn't made that group yet
    g_last_at = g_last.g;
    bg3_hold_first_frame(); // there is no view yet
    check(0, 0), check(1, 0);
    Group *g = g_view[0][16].g;
    memcpy(g_last.g + BEFORE, &g, 8);
    bg3_hold_first_frame(), check(0, 1), check(1, 0), assert(!bg3_hold_first_off());
    g = g_view[1][16].g, memcpy(g_last.g + BEFORE + 8, &g, 8); // another view later on
    bg3_hold_first_frame(), check(0, 1), check(1, 1);
    bg3_hold_first_frame(), check(0, 1), check(1, 1);
    bg3_view_groups(count, &g_seen), assert(g_seen == 34 && g_holding == 34);
    // Groups at work stay as they are until they are done.
    const uint32_t open = OPEN | 2, done = open | 8 | DONE;
    for (int i = 0; i < 17; i++) memcpy(g_view[0][i].g + FLAGS, &open, 4), memcpy(g_view[1][i].g + FLAGS, &done, 4);
    g_off = 1, bg3_hold_first_frame(), check(0, 1), check(1, 0);
    for (int i = 0; i < 17; i++) memcpy(g_view[0][i].g + FLAGS, &done, 4);
    g_off = 1, bg3_hold_first_frame(), check(0, 0), check(1, 0), assert(bg3_hold_first_off());
    // A view whose groups are linked in another way stays as it is, and so do groups that GameThread doesn't wait for.
    g = g_extra.g, memcpy(g_view[1][0x68 / 8].g + BEFORE + 8, &g, 8);
    memset(g_view[0][0x38 / 8].g + BEFORE, 0, 16), memcpy(g_view[0][0x38 / 8].g + BEFORE, &(Group *){g_view[0][0x28 / 8].g}, 8);
    memcpy(g_view[0][0x38 / 8].g + BEFORE + 8, &(Group *){g_extra.g}, 8);
    g_off = 0, bg3_hold_first_frame(), check(1, 0);
    assert(!queue(0, 0x08) && !queue(0, 0x10) && queue(0, 0x18) == 1 && queue(0, 0x20) == 1 && queue(0, 0x68) == 1);
    puts("ok");
}
