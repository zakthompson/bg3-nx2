#pragma once
#include <stdint.h>
// Finds out which code the processor is busy with; see profile.c.
void bg3_profile_code(uint64_t start, uint64_t size);     // where the game's translated code is
void bg3_profile_keep(void);                              // BG3_PROFILE_LONG: this frame is one of those to look at
void bg3_profile_frame(double ms, double submit_ms);      // after each frame; how long the thread that draws waited in submit
