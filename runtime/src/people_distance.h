#pragma once
#include <stdint.h>
// Leaves out figures far from the camera; see people_distance.c.
int bg3_people_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at); // before the game runs
void bg3_people_frame(void);                                                                                // after each frame of the world
// For people_rate.c, once one of its settings is there:
extern uint32_t bg3_people_watch;                     // 0: the cameras aren't looked for
float bg3_people_apart(const float *at);              // how far this is from the nearest camera of the last frames, squared; below 0: there was none
const void *bg3_people_root(const uint64_t *of);      // the root of the figure that a part or a piece of one belongs to, or NULL
