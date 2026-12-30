#include "events.h"
#include <pthread.h>
#include <stdint.h>
#include <string.h>

typedef struct { uint32_t type, ms; uint8_t data[48]; } Event;
_Static_assert(sizeof(Event) == 56, "SDL_Event");
enum { KEY_DOWN = 0x300, KEY_UP, AXIS = 0x650, BUTTON_DOWN, BUTTON_UP, FIRST_TRIGGER = 4 };
enum { CAP = 512, NONE = -1 };

static Event g_queue[CAP];
static uint32_t g_in, g_out; // events ever put in and taken
static uint8_t g_changed[768]; // in this round, by control
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static int is_stick(const Event *e) { return e->type == AXIS && e->data[4] < FIRST_TRIGGER; }
static int control(const Event *e) {
    switch (e->type) {
    case BUTTON_DOWN: case BUTTON_UP: return e->data[4];
    case AXIS: return is_stick(e) ? NONE : 256 + e->data[4];
    case KEY_DOWN: case KEY_UP: return 512 + e->data[8];
    default: return NONE;
    }
}
void events_push(const void *event) {
    Event e;
    memcpy(&e, event, sizeof e);
    pthread_mutex_lock(&g_lock);
    // Of a stick only the newest position matters. It mustn't move to before a button, though.
    for (uint32_t i = g_in; is_stick(&e) && i != g_out && is_stick(&g_queue[(i - 1) % CAP]); i--) {
        Event *old = &g_queue[(i - 1) % CAP];
        if (memcmp(old->data, e.data, 5)) continue; // another controller or axis
        *old = e;
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (g_in - g_out < CAP) g_queue[g_in++ % CAP] = e;
    pthread_mutex_unlock(&g_lock);
}
void events_text(const char *utf8) {
    enum { TEXT = 0x303, MOST = 31 }; // an event holds 32 bytes with the zero
    for (size_t left = strlen(utf8), n; left; utf8 += n, left -= n) {
        n = left < MOST ? left : MOST;
        while (n < left && n > 1 && ((uint8_t)utf8[n] & 0xC0) == 0x80) n--; // no character in two halves
        Event e = {.type = TEXT};
        const uint32_t window = 1;
        memcpy(e.data, &window, 4);
        memcpy(e.data + 4, utf8, n);
        events_push(&e);
    }
}
int events_pop(void *event) {
    pthread_mutex_lock(&g_lock);
    const Event *e = &g_queue[g_out % CAP];
    int which = g_out != g_in ? control(e) : NONE;
    int more = g_out != g_in && (which == NONE || !g_changed[which]);
    if (more) {
        if (which != NONE) g_changed[which] = 1;
        if (event) memcpy(event, e, sizeof *e);
        g_out++;
    } else {
        memset(g_changed, 0, sizeof g_changed);
    }
    pthread_mutex_unlock(&g_lock);
    return more;
}
