// BG3_LOCK_TRY_US=<us>: how long the console tries for a mutex that is taken before the thread goes to sleep; see platform/switch2/quick_lock.c.
// With BG3_AB=locks:<seconds> in turns with going to sleep at once. BG3_LOCK_LOG=1: lines every 300 frames, and whenever a turn ends.
#include "lock_try.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>

static void tell(uint32_t frames, int us) {
    fprintf(stderr, "[locks] tried for %d us\n", us);
    os_locks_tell(frames);
}
void bg3_lock_try_frame(void) {
    static int us = -1, set = -1, tells;
    static uint32_t frames;
    if (us < 0) {
        const char *e = getenv("BG3_LOCK_TRY_US"), *t = getenv("BG3_LOCK_LOG");
        us = e && atoi(e) > 0 ? atoi(e) : 0, tells = t && atoi(t);
    }
    const int now = us && !bg3_ab_off("locks") ? us : 0;
    if (now != set) {
        if (tells && frames) tell(frames, set), frames = 0; // so each line is about one way
        os_locks_try((uint32_t)(set = now));
    }
    if (tells && ++frames == 300) tell(frames, set), frames = 0;
}
