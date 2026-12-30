#pragma once
// How often the game's server thinks; see server_tick.c.
#include <stdint.h>
// Puts the hook into the translated code before it is sealed. 0: the code isn't what was expected.
int bg3_server_tick_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
void bg3_server_asked(void); // the player has pressed a button that asks for something
void bg3_server_begins(void); // the loading screen is gone, a level begins
void bg3_server_frame(void); // to be called with every frame of the world
