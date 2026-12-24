#include "devices.h"
#include "os.h"
#include <string.h>

void bg3_sdl_push_event(const void *event);

static void send(uint32_t type, uint8_t which, int value) {
    struct { uint32_t type, ms; int32_t pad; uint8_t which, state, unused[2]; int16_t value; uint8_t rest[38]; } e = {
        .type = type, .ms = (uint32_t)(os_monotonic_ns() / 1000000), .pad = 1, .which = which};
    _Static_assert(sizeof e == 56, "SDL_Event");
    if (type == 0x650) e.value = (int16_t)value;
    else e.state = (uint8_t)value;
    bg3_sdl_push_event(&e);
}
void pad_update(const Pad *now) {
    static Pad last;
    for (int i = 0; i < PAD_BUTTONS; i++) {
        int down = now->buttons >> i & 1;
        if (down != (int)(last.buttons >> i & 1)) send(down ? 0x651 : 0x652, (uint8_t)i, down);
    }
    for (int i = 0; i < PAD_AXES; i++)
        if (now->axis[i] != last.axis[i]) send(0x650, (uint8_t)i, now->axis[i]);
    last = *now;
}
