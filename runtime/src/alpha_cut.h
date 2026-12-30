#pragma once
// A picture shader of plants with the cut of their depth shader; see alpha_cut.c.
#include <stdint.h>
enum { ALPHA_LIMITS = 2 }; // below how much alpha something is cut: 0.2 or 0.5
static const float g_alpha_limit[ALPHA_LIMITS] = {0.2f, 0.5f};
// Whether this kill (the id of its block) only thins things out in the distance, by a pattern of dots.
int bg3_alpha_fades(const uint32_t *words, uint32_t n, const uint32_t *def, uint32_t bound, uint32_t killed);
// The place in the words of what makes each id; the caller frees it. NULL: the words make no sense.
uint32_t *bg3_alpha_defs(const uint32_t *words, uint32_t n);
// The texture's binding if this id is an alpha read from a texture of set 1, 0 if not
uint32_t bg3_alpha_binding(const uint32_t *words, uint32_t n, const uint32_t *def, uint32_t bound, uint32_t id);
// The only branch to this block, if it goes there when its condition is true
const uint32_t *bg3_alpha_branch(const uint32_t *words, uint32_t n, uint32_t to);
// A copy that drops every point whose alpha is below the limit; the caller frees it. NULL: not a shader for which this is possible.
uint32_t *bg3_alpha_twin(const uint32_t *words, uint32_t n, float limit, uint32_t *n_out, uint32_t *binding); // of the texture, in set 1
