#pragma once
#include <stdint.h>
// Which things of the level are near enough to be loaded, without working out what is settled already; see quick_spheres.c.
int bg3_quick_spheres_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at); // before the game runs
void bg3_quick_spheres_frame(void);                                                                                // after each frame of the world
