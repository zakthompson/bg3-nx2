#pragma once
#include <stdint.h>
// Moves figures far from the camera, and their clothes, only every few frames; see people_rate.c.
int bg3_people_rate_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at); // before the game runs, after bg3_people_code
void bg3_people_rate_frame(void);                                                                                // after each frame of the world
