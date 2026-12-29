#pragma once
#include <stdint.h>
// Where the pieces of streamed textures wait on their way to the graphics chip: only a log; see tile_steps.c.
int bg3_tile_steps_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
