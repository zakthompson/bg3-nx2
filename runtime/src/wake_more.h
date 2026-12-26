#pragma once
// A job that waits wakes a worker that sleeps, not one that works; see wake_more.c.
#include <stdint.h>
// Puts the hook into the translated code before it is sealed. 0: not asked for, or the code isn't what was expected.
int bg3_wake_more_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
void bg3_wake_more_frame(void); // after each picture
