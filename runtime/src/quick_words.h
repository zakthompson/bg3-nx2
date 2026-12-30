#pragma once
#include <stdint.h>
// See quick_words.c. To be called while the game's code is loaded: 1 if it was changed.
int bg3_quick_words_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size);
