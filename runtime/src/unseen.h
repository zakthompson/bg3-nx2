#pragma once
#include <vulkan/vulkan.h>
// BG3_UNSEEN=<triangles>: things with at least so many that had no pixel in the last frames aren't drawn; see unseen.c
enum { UNSEEN_DEPTH = 1, UNSEEN_PICTURE = 2, UNSEEN_MOVED = 3 }; // the passes: depth, G-buffer, motion vectors
int bg3_unseen_wanted(void); // the least triangles; 0: not wanted
int bg3_unseen_on(void); // wanted, there, and not switched off just now
void bg3_unseen_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev);
// Whether to leave a thing out of this pass. *thing: to be handed to bg3_unseen_begin, 0 if it isn't known.
int bg3_unseen_skip(int pass, uint64_t which, const float *place, uint32_t triangles, uint32_t *thing);
int bg3_unseen_begin(VkCommandBuffer cb, uint32_t thing); // around its draw in the G-buffer pass; -1: not asked
void bg3_unseen_end(VkCommandBuffer cb, int query);
void bg3_unseen_frame(void); // once per frame
// What the work for this takes, on all threads together; told every 600 frames
enum { UNSEEN_T_WHICH, UNSEEN_T_DECIDE, UNSEEN_T_ASK, UNSEEN_T_ANSWERS, UNSEEN_T_RESET, UNSEEN_TIMES };
uint64_t os_monotonic_ns(void);
static inline uint64_t bg3_unseen_ticks(void) { return os_monotonic_ns(); } // not cntvct_el0: a program may not read that on the console (logs 175, 176)
void bg3_unseen_took(int what, uint64_t since);
