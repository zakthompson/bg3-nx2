#pragma once
#include <stdint.h>
// Tests the boxes of the level against a view without a branch for each few of them; see quick_boxes.c.
int bg3_quick_boxes_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at); // before the game runs
void bg3_quick_boxes_frame(void);                                                                                // after each frame of the world
