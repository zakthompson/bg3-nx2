#pragma once
// Fewer and longer steps in the simulation of clothes and hair; see cloth_steps.c.
#include <stdint.h>

int bg3_cloth_steps_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
void bg3_cloth_steps_frame(void); // to be called with every frame of the world
