// The SDL events that wait for the game.
//
// The game asks for events once per frame, until there are none. If a button went down and up since the last frame, it
// would get both at once and not see the press. So a button, key or trigger changes only once in such a round: a second
// change ends the round and comes with the next frame. Nothing that was pressed gets lost, however slow the frames are.
#ifndef BG3_PLATFORM_EVENTS_H
#define BG3_PLATFORM_EVENTS_H

void events_push(const void *event); // 56 bytes, an SDL_Event; from any thread
void events_text(const char *utf8);  // typed text, in as many events as it takes
int events_pop(void *event);         // 0: no more in this round. `event` may be null.
#endif
