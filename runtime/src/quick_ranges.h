#pragma once
// The distances from which and up to which things are shown, looked at only for those that aren't out yet; see quick_ranges.c.
#include <stdint.h>
// Puts the hooks into the translated code before it is sealed. 0: not asked for, or the code isn't what was expected.
int bg3_quick_ranges_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
void bg3_quick_ranges_frame(void); // after each picture
