#pragma once
// ls::InstancingSystem hands its uploads over with the picture instead of waiting for each; see uploads_along.c.
#include <stdint.h>

int bg3_uploads_along_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
void bg3_uploads_along_frame(void); // to be called with every frame of the world
