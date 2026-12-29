// BG3_LOCK_TRY_US=<us>: how long the console tries for a mutex of ours or the driver's that is taken before the thread goes to sleep; see platform/switch2/quick_lock.c.
// BG3_GAME_LOCK_TRY_US=<us>: the same for the game's mutexes and read-write locks (platform/os/sync.c); without it a hundred times, as always.
// With BG3_AB=locks:<seconds> and gamelocks in turns with how it was. BG3_LOCK_LOG=1: lines every 300 frames, and whenever a turn ends.
#include "lock_try.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include "../../platform/os/sync.h"
#include <stdio.h>
#include <stdlib.h>

static int number(const char *name) {
    const char *e = getenv(name);
    return e && atoi(e) > 0 ? atoi(e) : 0;
}
static void tell(uint32_t frames, int ours, int game) {
    uint64_t n[3];
    sync_tried(n);
    fprintf(stderr, "[locks] tried for %d and %d us\n", ours, game);
    os_locks_tell(frames);
    fprintf(stderr, "[locks] the game's, per frame: %.1f were taken, %.1f of them got without sleeping; %.3f ms until they were got\n", (double)n[0] / frames, (double)n[1] / frames, (double)n[2] / 1e6 / frames);
}
void bg3_lock_try_frame(void) {
    static int ours = -1, game, set[2] = {-1, -1}, tells;
    static uint32_t frames;
    if (ours < 0) ours = number("BG3_LOCK_TRY_US"), game = number("BG3_GAME_LOCK_TRY_US"), tells = number("BG3_LOCK_LOG");
    const int now[2] = {ours && !bg3_ab_off("locks") ? ours : 0, game && !bg3_ab_off("gamelocks") ? game : 0};
    if (now[0] != set[0] || now[1] != set[1]) {
        if (tells && frames) tell(frames, set[0], set[1]), frames = 0; // so each line is about one way
        os_locks_try((uint32_t)(set[0] = now[0])), sync_try_ns((uint32_t)(set[1] = now[1]) * 1000);
    }
    if (tells && ++frames == 300) tell(frames, set[0], set[1]), frames = 0;
}
