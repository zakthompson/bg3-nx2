#pragma once
// Whether things are hidden behind others, worked out here; see quick_hidden.c.
#include <stdint.h>
// Puts the hook into the translated code before it is sealed. 0: not asked for, or the code isn't what was expected.
int bg3_quick_hidden_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
void bg3_quick_hidden_frame(void); // after each picture
