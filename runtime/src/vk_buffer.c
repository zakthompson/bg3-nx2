// Held at 30 frames per second, a frame that takes 38 ms is seen, even if the ones before it took 25: the pacer in vk_bridge.c lets the
// game sleep, and starts its clock again after a late frame. With a finished picture waiting, the late one isn't seen.
//
//   BG3_BUFFER=<1..3>     with BG3_FPS_CAP: so many finished pictures may wait. The system shows each for as long as the rate says, and
//                         the game waits only when no picture is free. Each costs one frame of delay between a button and the screen.
//                         1 needs no more memory than before, and the console's driver allows no more: it refuses a chain of 4 (log 136). BG3_AB=buffer:<seconds> takes turns with the pacer.
//   BG3_SHOWN_LOG=1       how long each picture really stayed on the screen. The driver doesn't tell (it has no VK_KHR_present_wait here), but
//                         the system gives an image free again when the next one has taken its place, and that can be looked up.
#include "vk_buffer.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include "../../platform/os/vulkan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int number(const char *name, int most) {
    const char *e = getenv(name);
    const int v = e ? atoi(e) : 0;
    return v < 0 ? 0 : v > most ? most : v;
}
static int g_most = 3;
static int pictures(void) {
    static int v = -1;
    if (v < 0) v = number("BG3_BUFFER", 3);
    return v < g_most ? v : g_most;
}
uint32_t bg3_buffer_images(uint32_t asked, uint32_t most) { // one on the screen, those that wait, and the one being drawn
    const int wanted = pictures();
    if (most) g_most = most > 5 ? 3 : most > 2 ? (int)most - 2 : 0;
    if (pictures() < wanted) fprintf(stderr, "[buffer] the driver allows %u pictures, so %d can wait instead of %d\n", most, pictures(), wanted);
    const uint32_t need = pictures() ? (uint32_t)pictures() + 2 : 0;
    return asked > need ? asked : need;
}
static int g_rate_held;
int bg3_buffer_rate(void) { return __atomic_load_n(&g_rate_held, __ATOMIC_RELAXED); }
int bg3_buffer_holds(int cap) {
    static int now;
    static uint64_t refused; // a bit for each rate
    const int want = cap > 0 && cap < 60 && !(refused >> cap & 1) && pictures() && !bg3_ab_off("buffer") ? cap : 0;
    if (plat_vk_screen_changed()) now = -1;
    if (want != now) {
        const int no = plat_vk_frame_rate(want ? want : 60);
        static uint64_t said;
        if (!(said >> want & 1)) fprintf(stderr, "[buffer] the screen shows %d per second, up to %d finished pictures wait: %s\n", want ? want : 60, pictures(), no ? "refused" : "yes");
        said |= 1ull << want;
        if (no && want) refused |= 1ull << want, plat_vk_frame_rate(60); // the pacer sleeps for it
        now = no ? 0 : want;
        __atomic_store_n(&g_rate_held, now, __ATOMIC_RELAXED);
    }
    if (now && 60 % now) { // 24: two and three refreshes in turn, as television shows films
        static int over;
        over += 60;
        plat_vk_refreshes(over / now), over %= now;
    }
    return now != 0;
}

// ---- How long each picture stays on the screen
typedef struct { unsigned n, brief, late, later; double sum; } Tally;
static Tally g_tally[2];

static void seen(uint64_t now, int side) { // the next picture is on the screen
    static uint64_t before;
    static char line[700];
    static int n, count;
    const double ms = before ? (double)(now - before) / 1e6 : 0;
    before = now;
    if (!ms) return;
    Tally *t = &g_tally[side];
    // Two refreshes are 33.3 ms, three 50, four 66.7. At 30 per second each picture stays for two, at 24 for two and three in turn.
    const int rate = bg3_buffer_rate() ? bg3_buffer_rate() : 30, least = 60 / rate, most = (59 + rate) / rate;
    const double refresh = 1000. / 60;
    t->n++, t->sum += ms, t->brief += ms < (least - 0.32) * refresh, t->late += ms > (most + 0.34) * refresh, t->later += ms > (most + 1.36) * refresh;
    n += snprintf(line + n, sizeof line - (size_t)n, " %u", (unsigned)(ms > 9999 ? 99990 : ms * 10));
    if (++count % 100) return;
    fprintf(stderr, "[shown] to %d:%s\n", count, line);
    n = 0;
    if (count % 1000) return;
    for (int s = 0; s < 2; s++)
        if (g_tally[s].n) fprintf(stderr, "[shown] %s: %u pictures, mean %.2f ms; too short %.2f%%, late %.2f%%, by more than a refresh %.2f%%\n", s ? "off" : "on ", g_tally[s].n,
                                  g_tally[s].sum / g_tally[s].n, 100. * g_tally[s].brief / g_tally[s].n, 100. * g_tally[s].late / g_tally[s].n, 100. * g_tally[s].later / g_tally[s].n);
}
static int look(uint64_t *before, uint64_t now_free, uint64_t now, int side) { // 1: another picture is on the screen
    const uint64_t more = now_free & ~*before;
    *before = now_free;
    if (more) seen(now, side);
    return more != 0;
}
static void watch(void *unused) {
    (void)unused;
    uint64_t before = ~0ull, free_now;
    os_thread_name("shown"), os_thread_ahead(); // it only sleeps, asks, and looks at the clock
    for (; !plat_vk_free_images(&free_now); os_sleep_ns(500000)) look(&before, free_now, os_monotonic_ns(), bg3_ab_side() || bg3_ab_off("buffer"));
    fprintf(stderr, "[shown] the system doesn't tell which pictures are free\n");
    os_thread_exit();
}
void bg3_shown_present(void) {
    static int asked;
    if (!asked++ && number("BG3_SHOWN_LOG", 1)) os_thread_start(watch, NULL, 0x10000);
}
