// When the screen holds the rate instead of the pacer, how many pictures that takes, and what is counted.
#include "../runtime/src/vk_buffer.c"
#include <assert.h>

static int g_off, g_rate, g_calls, g_no;
int bg3_ab_off(const char *name) { return !strcmp(name, "buffer") && g_off; }
int plat_vk_frame_rate(int fps) { return g_calls++, g_rate = fps, g_no && fps != 60 ? -1 : 0; }
static int g_refreshes, g_times;
int plat_vk_refreshes(int n) { assert(n == 2 || n == 3); return g_refreshes += n, g_times++, 0; }
static int g_other;
int plat_vk_screen_changed(void) { const int was = g_other; return g_other = 0, was; }
int plat_vk_free_images(uint64_t *set) { return (void)set, -1; }
int main(void) {
    setenv("BG3_BUFFER", "2", 1);
    assert(bg3_buffer_images(3, 0) == 4 && bg3_buffer_images(6, 8) == 6 && pictures() == 2);
    assert(!bg3_buffer_holds(60) && !g_calls); // no limit that is worth it
    assert(bg3_buffer_holds(30) && g_rate == 30 && bg3_buffer_holds(30) && g_calls == 1);
    g_off = 1, assert(!bg3_buffer_holds(30) && g_rate == 60 && g_calls == 2);
    g_off = 0, assert(bg3_buffer_holds(30) && g_rate == 30 && g_calls == 3);
    assert(bg3_buffer_holds(24) && g_rate == 24 && bg3_buffer_rate() == 24 && bg3_buffer_holds(30) && g_rate == 30 && bg3_buffer_rate() == 30); // a conversation
    g_refreshes = g_times = 0;
    for (int i = 0; i < 240; i++) assert(bg3_buffer_holds(24) && g_times == i + 1);
    assert(g_refreshes == 600), bg3_buffer_holds(30), assert(g_times == 240 && g_rate == 30); // 240 pictures in 10 s
    g_no = 1, assert(!bg3_buffer_holds(20) && g_rate == 60 && !bg3_buffer_rate()); // one rate refused: the others are asked for all the same
    g_no = 0, assert(bg3_buffer_holds(30) && g_rate == 30 && !bg3_buffer_holds(20) && g_rate == 60);
    g_off = 1, bg3_buffer_holds(30), g_off = 0, g_no = 1;
    assert(!bg3_buffer_holds(30) && g_rate == 60); // refused: the pacer goes on, and nobody asks again
    const int calls = g_calls; assert(!bg3_buffer_holds(30) && g_calls == calls);

    const double two = 1e9 / 30, three = 5e7;
    double t = 1e9; seen((uint64_t)t, 0);
    for (int i = 0; i < 97; i++) seen((uint64_t)(t += two), 0);
    seen((uint64_t)(t += three), 0), seen((uint64_t)(t += two / 2), 1), seen((uint64_t)(t += 2 * two), 1);
    assert(g_tally[0].n == 98 && g_tally[0].late == 1 && !g_tally[0].later && !g_tally[0].brief);
    assert(g_tally[1].n == 2 && g_tally[1].late == 1 && g_tally[1].later == 1 && g_tally[1].brief == 1);

    uint64_t before = 0x4; // pictures 0 and 1 are with the screen, 2 is free
    const unsigned n = g_tally[0].n;
    assert(!look(&before, 0x0, 1, 0) && g_tally[0].n == n); // the driver took it
    assert(look(&before, 0x1, (uint64_t)(t += two), 0) && !look(&before, 0x1, 3, 0) && g_tally[0].n == n + 1); // 1 took the place of 0
    { // at 24 per second: two and three refreshes in turn are as they should be, four are late
        const Tally was = g_tally[0];
        double u = t;
        g_rate_held = 24;
        for (int i = 0; i < 20; i++) seen((uint64_t)(u += i % 2 ? three : two), 0);
        assert(g_tally[0].n == was.n + 20 && g_tally[0].late == was.late && g_tally[0].brief == was.brief);
        seen((uint64_t)(u += 2 * two), 0), assert(g_tally[0].late == was.late + 1 && g_tally[0].later == was.later);
        g_rate_held = 0, g_tally[0] = was, seen((uint64_t)t, 0), g_tally[0] = was;
    }
    assert(look(&before, 0x2, (uint64_t)(t += two), 0) && g_tally[0].n == n + 2 && g_tally[0].late == 1); // 0 was taken and 1 became free in between
    assert(bg3_buffer_images(3, 3) == 3 && pictures() == 1); // the console's driver allows no fourth
    assert(bg3_buffer_images(2, 2) == 2 && pictures() == 0);
    puts("ok");
    return 0;
}
