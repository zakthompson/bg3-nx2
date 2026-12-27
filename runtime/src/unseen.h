#pragma once
#include "vk_index.h"
#include <vulkan/vulkan.h>
// BG3_UNSEEN=<triangles>: things with at least so many that have no pixel aren't drawn; see unseen.c
enum { UNSEEN_DEPTH = 1, UNSEEN_PICTURE = 2, UNSEEN_MOVED = 3, UNSEEN_SUN = 4, UNSEEN_PASSES }; // the passes: depth, G-buffer, motion vectors, and one of the sun's shadow maps
// The passes in which things and boxes are asked about. The first three share one answer per thing; each of the sun's maps has its own.
static inline int bg3_unseen_asks(int pass) { return pass == UNSEEN_PICTURE || pass == UNSEEN_SUN; }
static inline uint64_t bg3_unseen_in_map(uint64_t which, uint64_t map) { // the same thing as something of its own in that map
    if (!which) return 0;
    which = (which ^ map) * 0x9e3779b97f4a7c15ull, which ^= which >> 29;
    return which ? which : 1;
}
int bg3_unseen_wanted(void); // the least triangles; 0: not wanted
int bg3_unseen_on(void); // wanted, there, and not switched off just now
void bg3_unseen_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev);
// What to do with a thing in this pass: leave it out, have its box asked about instead (bg3_unseen_instead), and find its box (bg3_unseen_box; then
// it may be left out later). *thing: its number for these and for bg3_unseen_begin, 0 if it isn't known. at: where its n instances are.
enum { UNSEEN_INSTANCES = 32 }; // more are always drawn
enum { UNSEEN_SKIP = 1, UNSEEN_ASK_BOX = 2, UNSEEN_WANTS_BOX = 4 };
int bg3_unseen_skip(int pass, uint64_t which, const Placement *at, uint32_t n, uint32_t triangles, uint32_t *thing);
void bg3_unseen_box(uint32_t thing, uint64_t which, const ModelBox *box);
void bg3_unseen_instead(VkCommandBuffer cb, uint32_t thing, uint64_t which, const Placement *at, uint32_t n);
void bg3_unseen_pass_end(VkCommandBuffer cb, VkPipeline last, VkBuffer vertices, VkDeviceSize at); // before a pass ends in which things are asked about; what the game has bound
int bg3_unseen_begin(VkCommandBuffer cb, uint32_t thing); // around its draw in such a pass; -1: not asked
void bg3_unseen_end(VkCommandBuffer cb, int query);
void bg3_unseen_frame(uint32_t spare_us); // once per frame; how long the game waited for the screen in the one before
// What the work for this takes, on all threads together; told every 600 frames
enum { UNSEEN_T_WHICH, UNSEEN_T_DECIDE, UNSEEN_T_ASK, UNSEEN_T_ANSWERS, UNSEEN_T_RESET, UNSEEN_T_WAIT, UNSEEN_T_LOOKED, UNSEEN_TIMES };
uint64_t os_monotonic_ns(void);
static inline uint64_t bg3_unseen_ticks(void) { return os_monotonic_ns(); } // not cntvct_el0: a program may not read that on the console (logs 175, 176)
void bg3_unseen_took(int what, uint64_t since);
