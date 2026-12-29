#pragma once
#include <stdint.h>
// Bodies with joints in the physics: how often the solver goes over them, and which are awake; see joints.c.
int bg3_joints_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
void bg3_joints_frame(void);
