// What the game is doing at large: its client goes through states such as LoadModule, LoadMenu, Menu, LoadSession, Running. The log gets a line for each
// change with the time that the last one took, so that it tells where a loading time goes.
//
//   BG3_LOAD_FPS=<rate>  so many pictures per second while the player only waits for a loading screen, if BG3_FPS_CAP is lower. The game hands over the
//                        streamed pieces of textures once per picture, and it waits at 100 % until none have been missing for 6 pictures in a row, or
//                        for 20 s. Held at 30 that took 12 to 17 s before the title, at 60 it took 7 to 10 (on the Mac);
//                        after a level the times differ too much from run to run to tell.
//   BG3_TITLE_WAIT=<s>   the title waits so many seconds at most for the finest pieces of its textures, instead of 20. They then come while it is shown. The
//                        wait after a level stays as it is.
//   BG3_STATE_CODE=1     the address of the function that says whether a state is over as well, to look it up in the listing.
#include "load_state.h"
#include "server_tick.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The log of the game itself has these changes too, but only in whole seconds: LC_ALL=C grep "CLIENT STATE SWAP" network*.log
enum { STATES = 0x23, LOAD_MENU = 6, RUNNING = 18, LONGEST = 0x30 /* in LoadMenu, s */, OVER = 0x30 /* in a state's table of functions */ };
static const uint64_t LOAD_MENU_TABLE = 0x1479e1200, CLIENT = 0x147b76950, NAMES = 0x1479e08e8;
static int g_state = -1;
static uint64_t at64(uint64_t p) { uint64_t v; memcpy(&v, (const void *)(uintptr_t)p, 8); return v; }
int bg3_load_state(void) { return __atomic_load_n(&g_state, __ATOMIC_RELAXED); }
// The states in which the player only waits. Not Movie (25), Installation (26) and Lobby (28), nor those in which there is something to play or choose.
static int waits(int state) {
    static const uint64_t those = 1ull << 1 | 1ull << 2 | 1ull << 3 | 1ull << 4 | 1ull << 6 | 1ull << 9 | 1ull << 10 | 1ull << 11 | 1ull << 12 | 1ull << 13 | 1ull << 14 | 1ull << 15 |
                                  1ull << 17 | 1ull << 20 | 1ull << 22 | 1ull << 23 | 1ull << 24 | 1ull << 29 | 1ull << 32 | 1ull << 33;
    return state >= 0 && state < STATES && those >> state & 1;
}
int bg3_loading(void) { return waits(bg3_load_state()); }
int bg3_load_rate(int cap) {
    static int rate = -1;
    if (rate < 0) rate = getenv("BG3_LOAD_FPS") ? atoi(getenv("BG3_LOAD_FPS")) : 0;
    return cap > 0 && cap < rate && waits(bg3_load_state()) ? rate : cap;
}
static void shorter_title(uint64_t state, uint64_t moved) {
    const char *const e = getenv("BG3_TITLE_WAIT");
    const float to = e ? (float)atof(e) : 0;
    float is;
    if (to <= 0 || at64(state) != LOAD_MENU_TABLE + moved) return;
    memcpy(&is, (const void *)(uintptr_t)(state + LONGEST), 4);
    if (is == 20 && to < is) memcpy((void *)(uintptr_t)(state + LONGEST), &to, 4);
}
void bg3_load_state_frame(uint64_t moved) { // with each picture
    static uint64_t since;
    const uint64_t client = at64(CLIENT + moved), machine = client ? at64(client + 0x88) : 0, state = machine ? at64(machine) : 0;
    if (!state) return;
    uint32_t now;
    memcpy(&now, (const void *)(uintptr_t)(machine + 8), 4);
    if ((int)now == g_state || now >= STATES) return;
    const uint64_t t = os_monotonic_ns();
    const char *const name = (const char *)(uintptr_t)at64(NAMES + moved + now * 8ull);
    fprintf(stderr, "[state] %.1f s: %s", (double)t / 1e9, name);
    if (g_state >= 0) fprintf(stderr, "; %s took %.1f s", (const char *)(uintptr_t)at64(NAMES + moved + (uint64_t)g_state * 8), (double)(t - since) / 1e9);
    if (getenv("BG3_STATE_CODE")) fprintf(stderr, "; over: %llx", (unsigned long long)(at64(at64(state) + OVER) - moved));
    fputc('\n', stderr);
    if (now == RUNNING && waits(g_state)) bg3_server_begins();
    if (now == LOAD_MENU) shorter_title(state, moved);
    since = t, __atomic_store_n(&g_state, (int)now, __ATOMIC_RELAXED);
}
