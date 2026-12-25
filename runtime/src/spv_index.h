#pragma once
#include <stdint.h>
// Rewrites a shader that chooses between the elements of an array of textures with a branch for each; see spv_index.c.
// Returns the new shader (free it) and counts the places, or NULL if there are none.
uint32_t *bg3_spv_index_textures(const uint32_t *words, uint32_t count, uint32_t *out_count, int *places);
