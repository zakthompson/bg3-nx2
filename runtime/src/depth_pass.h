#pragma once
// Which things the pass that draws depth only can leave out; see depth_pass.c.
#include <stdint.h>
enum { DEPTH_NONE, DEPTH_SOLID, DEPTH_HOLES,          // pipelines of the pass that draws depth only: without and with a shader that cuts holes
       PICTURE_EQUAL, PICTURE_SOLID, PICTURE_HOLES }; // of the pass after it: needs the depth to be there already; draws it itself, and doesn't cut holes, or does
void bg3_depth_pipeline(uint64_t pipeline, int kind); // for every graphics pipeline, as handles are used again
int bg3_depth_kind(uint64_t pipeline);
// Every draw of the two passes. model: 0 if it isn't known. In the first pass: whether it can be left out.
int bg3_depth_draw(uint64_t model, int kind, uint32_t triangles);
void bg3_depth_frame(void);
