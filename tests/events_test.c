// Presses must reach the game one change per frame, whatever happened between two frames.
#include "../platform/os/events.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint32_t type, ms; int32_t pad; uint8_t which, state, unused[2]; int16_t value; uint8_t rest[38]; } Event;
static void button(int b, int down) { events_push(&(Event){.type = down ? 0x651 : 0x652, .pad = 1, .which = (uint8_t)b, .state = (uint8_t)down}); }
static void axis(int a, int v) { events_push(&(Event){.type = 0x650, .pad = 1, .which = (uint8_t)a, .value = (int16_t)v}); }
static char g_got[256];
static const char *round_(void) {
    Event e;
    g_got[0] = 0;
    while (events_pop(&e)) {
        size_t n = strlen(g_got);
        if (e.type == 0x650) snprintf(g_got + n, sizeof g_got - n, "x%d=%d ", e.which, e.value);
        else snprintf(g_got + n, sizeof g_got - n, "%s%d ", e.type == 0x651 ? "+" : "-", e.which);
    }
    return g_got;
}
#define ROUND(want) do { const char *got = round_(); if (strcmp(got, want)) { printf("line %d: \"%s\", not \"%s\"\n", __LINE__, got, want); return 1; } } while (0)

int main(void) {
    ROUND("");
    button(0, 1), button(0, 0); // a tap within one frame
    ROUND("+0 "); ROUND("-0 "); ROUND("");
    button(0, 1), button(0, 0), button(0, 1), button(0, 0); // two taps
    ROUND("+0 "); ROUND("-0 "); ROUND("+0 "); ROUND("-0 "); ROUND("");
    button(1, 1), button(2, 1), button(1, 0), button(2, 0); // the order stays
    ROUND("+1 +2 "); ROUND("-1 -2 "); ROUND("");
    axis(5, 32767), axis(5, 0); // triggers are buttons
    ROUND("x5=32767 "); ROUND("x5=0 "); ROUND("");
    for (int i = 1; i <= 5000; i++) axis(0, i), axis(1, -i); // a stick doesn't fill the queue
    button(0, 1), axis(0, 7), axis(0, 8), button(0, 0);
    ROUND("x0=5000 x1=-5000 +0 x0=8 "); ROUND("-0 "); ROUND("");
    // Text: whole characters, 31 bytes at most, and nothing lost
    const char *typed[] = {"", "Tav", "0123456789012345678901234567890", "01234567890123456789012345678901", "\u00e4\u00f6\u00fc\u00e4\u00f6\u00fc\u00e4\u00f6\u00fc\u00e4\u00f6\u00fc\u00e4\u00f6\u00fc\u00e4\u00f6\u00fc",
                           "abc\U0001F409\U0001F409\U0001F409\U0001F409\U0001F409\U0001F409\U0001F409\U0001F409\u6f22\u5b57\u6f22\u5b57"};
    const int events[] = {0, 1, 1, 2, 2, 2};
    for (size_t i = 0; i < sizeof typed / sizeof *typed; i++) {
        char all[256] = "";
        Event e;
        int n = 0;
        for (events_text(typed[i]); events_pop(&e); n++) {
            const char *part = (const char *)&e + 12; // SDL_TextInputEvent
            if (e.type != 0x303 || strlen(part) > 31 || !*part || ((uint8_t)*part & 0xC0) == 0x80) { printf("text %zu: a wrong event\n", i); return 1; }
            strcat(all, part);
        }
        if (n != events[i] || strcmp(all, typed[i])) { printf("text %zu: %d events, \"%s\"\n", i, n, all); return 1; }
    }
    puts("ok");
    return 0;
}
