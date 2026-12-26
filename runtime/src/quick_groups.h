#pragma once
// The game's search for the next group of things that has something in it; see quick_groups.c.
#include <stdint.h>
// Puts the hooks into the translated code before it is sealed. Returns how many of the four functions have one.
int bg3_quick_groups_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
void bg3_quick_groups_frame(void); // to be called with every frame of the world
