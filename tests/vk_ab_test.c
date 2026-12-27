// The turns go on, off, off, on; only frames with the world count; and each side gets its own times.
#include "../runtime/src/vk_ab.c"
#include <assert.h>
#include <math.h>
#include <sys/wait.h>
#include <unistd.h>

volatile uint64_t bg3_played_from;
uint32_t bg3_chip_us(uint32_t *n) { (void)n; return bg3_ab_side() ? 20000 : 10000; }
// With BG3_AB_SWAP=1 every turn is the other one, from the first on.
static void swapped(void) {
    setenv("BG3_AB", "fences:3", 1), setenv("BG3_AB_SWAP", "1", 1);
    bg3_played_from = 100;
    char order[9] = "";
    unsigned long long world = 200;
    for (int t = 0; t < 8; t++) {
        order[t] = bg3_ab_off("fences") ? 'f' : 'n';
        for (int i = 0; i < 100; i++) bg3_ab_frame(30, ++world);
    }
    assert(!strcmp(order, "fnnffnnf") && g_side[0].turns == 4 && g_side[1].turns == 4);
    _exit(0);
}
int main(void) {
    int how;
    if (!fork()) swapped();
    assert(wait(&how) > 0 && !how);
    setenv("BG3_AB", "fences+merge:3", 1);
    assert(!bg3_ab_off("fences"));
    for (int i = 0; i < 500; i++) bg3_ab_frame(900, 100); // loading
    bg3_played_from = 100;
    assert(!g_side[0].n && !bg3_ab_off("fences"));
    unsigned long long world = 200;
    char order[9] = "";
    for (int t = 0; t < 8; t++) {
        const int off = bg3_ab_off("fences");
        order[t] = off ? 'f' : 'n';
        assert(bg3_ab_off("merge") == off && !bg3_ab_off("fence") && !bg3_ab_off("other"));
        for (int i = 0; i < (off ? 60 : 100); i++) bg3_ab_frame(off ? 50 : 30, ++world);
    }
    assert(!strcmp(order, "nffnnffn"));
    assert(g_side[0].turns == 4 && g_side[1].turns == 4);
    assert(g_side[0].sum / g_side[0].n == 30 && g_side[1].sum / g_side[1].n == 50);
    assert(g_side[0].chip / g_side[0].n == 10 && g_side[1].chip / g_side[1].n == 20);
    assert(part(&g_side[0], 0.5) == 30.25 && part(&g_side[1], 0.99) == 50.25);
    // Long and short frames that are done two at a time, as far shadows every other frame make them
    const unsigned n = g_side[0].n + g_side[1].n;
    const double sum = g_side[0].sum + g_side[1].sum;
    for (int i = 0; i < 60; i++) world += 2, bg3_ab_frame(40, world), bg3_ab_frame(20, world);
    assert(g_side[0].n + g_side[1].n - n > 80 && fabs((g_side[0].sum + g_side[1].sum - sum) / (g_side[0].n + g_side[1].n - n) - 30) < 0.5);
    puts("ok");
}
