#pragma once
#include <stdint.h>
// What runs while GameThread stands still for the drawing (BG3_TURNS); see turns.c. Before the code is sealed; 1: is on.
int bg3_turns_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
void bg3_turns_frame(void); // after each frame of the world
