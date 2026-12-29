#pragma once
// Asks for what the next draws need before the game's loop over its list of draws gets to them; see draws_ahead.c.
#include <stdint.h>
// Puts the hooks into the translated code before it is sealed. 0: not asked for, or the code isn't what was expected.
int bg3_draws_ahead_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
void bg3_draws_ahead_frame(void); // with every frame
