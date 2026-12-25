#pragma once
#include <stdint.h>
// What GameThread's own part of a frame waits for (BG3_SYSTEMS); see systems.c. Before the code is sealed; 1: is on.
int bg3_systems_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
void bg3_systems_frame(void); // after each frame of the world
