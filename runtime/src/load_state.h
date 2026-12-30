#pragma once
#include <stdint.h>
// Which of its large states the game's client is in; see load_state.c.
void bg3_load_state_frame(uint64_t moved);
int bg3_load_state(void); // the game's number of it, -1: not known yet
int bg3_loading(void);    // whether the player only waits for a loading screen
int bg3_load_rate(int cap); // the pictures per second to hold now, if `cap` is the limit when playing
