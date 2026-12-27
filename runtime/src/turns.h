#pragma once
#include <stdint.h>
// What runs while GameThread stands still for the drawing (BG3_TURNS); see turns.c. Before the code is sealed; 1: is on.
int bg3_turns_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
void bg3_turns_frame(void); // after each frame of the world
extern void (*bg3_turns_begins)(uint64_t run); // called with the function of each job before it begins; for tests
uint64_t bg3_turns_job(int *depth); // the function of the job that this thread is in, and how many are in each other; 0: none
