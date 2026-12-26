#pragma once
// Loads that needn't wait for the stores before them; see quick_loads.c.
#include <stdint.h>
// To be called last, right before the translated code is sealed. Returns how many accesses it changed.
uint32_t bg3_quick_loads_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size);
