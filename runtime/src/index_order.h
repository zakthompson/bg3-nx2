#pragma once
#include <stdint.h>
// Puts the triangles of a model in an order in which neighbours follow each other, so that the graphics chip computes fewer
// vertices twice; see index_order.c. `bytes` is 2 or 4 for each index. Returns 0 if that isn't worth it, and then `out` is
// undefined. The runs of the vertex shader before and after are an estimate.
int bg3_index_order(const void *in, void *out, uint32_t count, int bytes, uint32_t *before, uint32_t *after);
// How often the vertex shader runs: a batch has up to 32 different vertices and 64 triangles, and shares nothing with the next.
// Compared with the console's own counters, this is right to within a few percent for most passes.
uint32_t bg3_index_runs(const uint32_t *index, uint32_t count, uint32_t vertices);
