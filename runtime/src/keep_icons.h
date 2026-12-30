// See keep_icons.c.
#pragma once
#include <stdint.h>
// Replaces the function in the translated code before it starts; returns in how many places.
int bg3_keep_icons_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size);
