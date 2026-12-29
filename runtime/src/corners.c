// The shade in corners and folds (ambient occlusion, SSAO) costs the console's graphics chip 1.3 ms per frame (log 431). From the game's own high camera
// it is hard to see; close up it gives faces and clothes their depth, and conversations have time for it, as they run at 24.
//
//   BG3_CORNERS=2  only in conversations and scenes, and when the console is docked. BG3_AB=corners:<s> compares.
//   BG3_CORNERS=1  always. 0 or not set: as the game's options say
//
// The game's options hold a byte for it that is read anew for every frame. It also gets into the file with the options when they are saved, which
// is why it is set both ways here.
#include "corners.h"
#include "conversation.h"
#include "vk_ab.h"
#include <stdint.h>
#include <stdlib.h>

extern uint64_t g_bg3_moved;
extern int bg3_render_docked; // render_size.c
enum { OPTIONS = 0x7d6b180, SSAO = 0x5a };

static int wanted(void) {
    static int v = -1;
    if (v < 0) { const char *e = getenv("BG3_CORNERS"); v = e ? atoi(e) : 0; }
    return v;
}
int bg3_corners_wanted(void) { return wanted() == 2; }
void bg3_corners_frame(void) {
    if (wanted() != 1 && wanted() != 2) return;
    const uint64_t options = *(volatile uint64_t *)(uintptr_t)(0x140000000 + g_bg3_moved + OPTIONS);
    if (options < 0x10000 || options >> 47) return; // not there yet
    volatile uint8_t *at = (volatile uint8_t *)(uintptr_t)(options + SSAO);
    const uint8_t want = wanted() == 1 || bg3_ab_off("corners") || __atomic_load_n(&bg3_render_docked, __ATOMIC_RELAXED) || bg3_conversation_on();
    if (*at != want) *at = want;
}
