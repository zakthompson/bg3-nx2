#pragma once
#include <stdint.h>
// Leaves out figures far from the camera; see people_distance.c.
int bg3_people_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at); // before the game runs
void bg3_people_frame(void);                                                                                // after each frame of the world
