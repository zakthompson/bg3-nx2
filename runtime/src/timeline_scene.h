#pragma once
// A timeline whose scene isn't there yet; see timeline_scene.c.
#include <stdint.h>

int bg3_timeline_scene_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at); // 1: the check is in
