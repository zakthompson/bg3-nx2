#pragma once
// GameThread doesn't wait for clothes and hair before it works out the interface; see cloth_beside.c.
#include <stdint.h>
// Puts the hooks into the translated code before it is sealed. 0: not asked for, or the code isn't what was expected.
int bg3_cloth_beside_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at, uint64_t moved);
