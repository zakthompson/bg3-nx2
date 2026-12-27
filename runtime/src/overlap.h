#pragma once
#include <stdint.h>
// GameThread goes on with the next frame while the last one is still being drawn (BG3_OVERLAP); see overlap.c.
int bg3_overlap_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at); // before the code is sealed; 1: is on
void bg3_overlap_frame(void); // after each frame of the world
void bg3_overlap_tell(void);  // for a game that stands still: what is being waited for
// For the Mac's tool that watches memory (platform/mac/watch.c): called on GameThread as it lets the drawing start and as it goes
// on, around every system (of: its node), and before it does what it held back.
enum { OVERLAP_SIGNALS, OVERLAP_GOES_ON, OVERLAP_SYSTEM, OVERLAP_SYSTEM_ENDS, OVERLAP_WAITED, OVERLAP_OPENS, OVERLAP_HELD };
extern void (*bg3_overlap_watch)(int what, const void *of);
