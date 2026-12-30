#pragma once
#include <stdint.h>
int bg3_quick_names_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size); // how many places were changed; see quick_names.c
