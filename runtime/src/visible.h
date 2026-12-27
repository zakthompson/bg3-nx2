#pragma once
#include <vulkan/vulkan.h>
// BG3_VISIBLE_LOG=1: how many of the things in the G-buffer pass leave no pixel in the picture; see visible.c
int bg3_visible_wanted(void);
void bg3_visible_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev);
int bg3_visible_begin(VkCommandBuffer cb, uint64_t triangles); // before a draw; -1: this one isn't counted
void bg3_visible_end(VkCommandBuffer cb, int query);
void bg3_visible_frame(void); // once per frame
typedef struct { uint32_t draws, unseen; uint64_t triangles, unseen_triangles; } Visible;
void bg3_visible_add(Visible *v, uint64_t triangles, uint64_t pixels);
