#pragma once
#include <vulkan/vulkan.h>
// BG3_UNSEEN=1: things that had no pixel in the last frames aren't drawn; see unseen.c
enum { UNSEEN_DEPTH = 1, UNSEEN_PICTURE = 2, UNSEEN_MOVED = 3 }; // the passes: depth, G-buffer, motion vectors
int bg3_unseen_wanted(void);
int bg3_unseen_on(void); // wanted, there, and not switched off just now
void bg3_unseen_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev);
// Whether to leave a thing out of this pass. *thing: to be handed to bg3_unseen_begin, 0 if it isn't known.
int bg3_unseen_skip(int pass, uint64_t which, const float *place, uint32_t triangles, uint32_t *thing);
int bg3_unseen_begin(VkCommandBuffer cb, uint32_t thing); // around its draw in the G-buffer pass; -1: not asked
void bg3_unseen_end(VkCommandBuffer cb, int query);
void bg3_unseen_frame(void); // once per frame
