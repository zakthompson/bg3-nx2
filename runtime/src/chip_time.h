#pragma once
// How long the graphics chip works on a frame; see chip_time.c.
#include <vulkan/vulkan.h>
int bg3_chip_wanted(void); // somebody wants to know
void bg3_chip_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev, float ns_per_tick, uint32_t valid_bits);
PFN_vkVoidFunction bg3_chip_function(const char *name, PFN_vkVoidFunction driver); // `driver` itself if nobody wants to know
void bg3_chip_frame(void);         // with every picture
int bg3_chip_busy(void);           // the chip has too little time: what costs little of the picture should go
uint32_t bg3_chip_us(uint32_t *n); // of the newest frame that is known, a few frames ago; n: counts these frames. 0: nothing is known yet
// The time covered by n spans of a start and an end each, where several cover the same time counted once. Sorts them.
uint64_t bg3_chip_covered(uint64_t (*span)[2], uint32_t n);
