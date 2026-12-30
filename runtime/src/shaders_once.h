#pragma once
#include <stdint.h>
// Whether the game has to build all its shaders at this start; see shaders_once.c.
void bg3_shaders_driver(const uint8_t *uuid); // VK_UUID_SIZE bytes, the driver's own number
void bg3_shaders_frame(uint8_t *loaded, int played); // with each picture
