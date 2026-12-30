// See game_leaks.c.
#pragma once
#include <stdint.h>
// Changes the translated code before it starts; returns in how many places.
int bg3_game_leaks_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t exec);
