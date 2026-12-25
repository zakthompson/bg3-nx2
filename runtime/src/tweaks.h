#pragma once
#include <stdint.h>
// Applies what the environment asks for; see tweaks.c. `meta` is the image's file up to its code, with `fns` functions.
void bg3_tweak_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size);
