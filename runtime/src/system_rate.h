#pragma once
// Systems of the game that needn't run in every frame; see system_rate.c.
#include <stdint.h>
// Puts the hooks into the translated code before it is sealed. moved: how far the game's program is from its own addresses.
// 0: not asked for, or the code isn't what was expected.
int bg3_system_rate_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at, uint64_t moved);
void bg3_system_rate_frame(void); // to be called with every frame of the world
