#include "devices.h"
#include "os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void bg3_sdl_push_event(const void *event);
void bg3_shot_film(void); // vk_shot.c
void bg3_server_asked(void); // server_tick.c
int bg3_hide_ui_wanted(void), bg3_hide_ui_pressed(void); // hide_ui.c
int bg3_story_pressed(void); // story.c

extern volatile uint64_t bg3_world_frames;
volatile uint64_t bg3_played_from; // with how many frames of the world the player first did something; 0: not yet

static void send(uint32_t type, uint8_t which, int value) {
    struct { uint32_t type, ms; int32_t pad; uint8_t which, state, unused[2]; int16_t value; uint8_t rest[38]; } e = {
        .type = type, .ms = (uint32_t)(os_monotonic_ns() / 1000000), .pad = 1, .which = which};
    _Static_assert(sizeof e == 56, "SDL_Event");
    if (type == 0x650) e.value = (int16_t)value;
    else e.state = (uint8_t)value;
    bg3_sdl_push_event(&e);
}
// Films the first time that the camera is turned for a second. No button: the game has a use for all of them, even for both
// sticks pressed together (its photo mode).
static void film_a_turn(const Pad *now) {
    static uint64_t since;
    static int done;
    uint64_t t = os_monotonic_ns();
    if (now->axis[PAD_RX] < 16000 && now->axis[PAD_RX] > -16000) since = 0;
    else if (!since) since = t;
    else if (!done && t - since > 1000000000) done = 1, bg3_shot_film();
}
void pad_update(const Pad *now) {
    static Pad last;
    static int taken; // the left stick is down for the story tool, and the game isn't told
    for (int i = 0; i < PAD_BUTTONS; i++) {
        int down = now->buttons >> i & 1;
        if (down == (int)(last.buttons >> i & 1)) continue;
        if (i == PAD_R3 && bg3_hide_ui_wanted()) {
            if (down) bg3_hide_ui_pressed();
            continue;
        }
        if (i == PAD_L3 && down && bg3_story_pressed()) taken = 1;
        if (i == PAD_L3 && taken) {
            taken = down;
            continue;
        }
        send(down ? 0x651 : 0x652, (uint8_t)i, down);
        if (down && (i == 0 || i == 2 || i == 3)) bg3_server_asked(); // A, X, Y
        static int log = -1; // to see how long the game takes to react (conversation.c)
        if (log < 0) log = getenv("BG3_QUERIES") != NULL;
        if (log && down) fprintf(stderr, "[pad] %.2f s: button %d\n", (double)os_monotonic_ns() / 1e9, i);
    }
    for (int i = 0; i < PAD_AXES; i++)
        if (now->axis[i] != last.axis[i]) send(0x650, (uint8_t)i, now->axis[i]);
    film_a_turn(now);
    if (!bg3_played_from && bg3_world_frames) { // a stick at rest may be a little off its middle
        int moved = now->buttons != last.buttons;
        for (int i = 0; i < PAD_AXES; i++) moved |= now->axis[i] > 16000 || now->axis[i] < -16000;
        if (moved) bg3_played_from = bg3_world_frames;
    }
    last = *now;
}
