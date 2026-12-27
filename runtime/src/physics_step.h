#pragma once
// Fewer and longer steps of the physics; see physics_step.c.
#include <stdint.h>

int bg3_physics_step_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
void bg3_physics_step_frame(void); // to be called with every frame of the world
