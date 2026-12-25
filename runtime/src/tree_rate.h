#pragma once
// How fast PhysX builds its search trees anew; see tree_rate.c.
#include <stdint.h>
// Puts the hook into the translated code before it is sealed. 0: not asked for, or the code isn't what was expected.
int bg3_tree_rate_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
void bg3_tree_rate_frame(void); // to be called with every frame of the world
