#pragma once
#include <stdint.h>
// Several threads record the sun's second shadow map; see shadow_parts.c.
int bg3_shadow_parts_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at); // before the game runs
void bg3_shadow_parts_frame(void);                                                                                // after each frame of the world
