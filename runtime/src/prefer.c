// While the world is drawn all six cores have work, and all threads have the same priority: whoever holds up the frame has to queue
// for a core like everybody else, up to 10 ms at a time.
//
//   BG3_PREFER=<name>[,<name>…]  lets these threads (GameThread, main) go first: one step above the others. With
//                                BG3_AB=prefer:<seconds> in turns with the same priority for all.
//
// A preferred thread that waits in a loop gives its core away only by sleeping, which bg3_smart_yield (threads.c) does soon.
#include "prefer.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void bg3_prefer_frame(void) {
    static uint32_t frame;
    static int before = -1;
    const char *names = getenv("BG3_PREFER");
    if (!names || !*names) return;
    const int on = !bg3_ab_off("prefer");
    if (on == before && ++frame % 300) return; // now and then again: the game may have started another thread of that name
    const int changed = on != before, first = before < 0;
    before = on;
    for (const char *n = names; *n;) {
        char name[16];
        const size_t l = strcspn(n, ",");
        snprintf(name, sizeof name, "%.*s", (int)(l < 15 ? l : 15), n);
        const int threads = l ? os_thread_prefer(name, on) : 0;
        if (l && (first || (!threads && changed))) fprintf(stderr, "[prefer] %s: %d threads go %s\n", name, threads, on ? "first" : "with the others");
        n += l, n += *n == ',';
    }
}
