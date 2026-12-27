#pragma once
#include "vk_index.h"
#include <vulkan/vulkan.h>
// Draws boxes around what unseen.c left out, to ask the graphics chip whether something of them can be seen; see unseen_box.c
typedef struct { float low[3], high[3]; Placement at; } PlacedBox; // in the model's own coordinates, and where it is
enum { BOXES = 4096 }; // at the most in a frame
void bg3_box_device(PFN_vkGetInstanceProcAddr gipa, PFN_vkGetDeviceProcAddr gdpa, VkInstance instance, VkPhysicalDevice gpu, VkDevice dev);
// Every layout the game makes: it makes one for nearly each pipeline, but there are few different ones.
void bg3_box_set_layout(VkDescriptorSetLayout l, const VkDescriptorSetLayoutCreateInfo *in);
void bg3_box_layout(VkPipelineLayout l, const VkPipelineLayoutCreateInfo *in);
// Every pipeline the game makes. depth_only: for the pass that draws the picture's depth. asks: for one in which boxes are drawn, 1: the picture's,
// which is drawn into the finished depth; 2: a shadow map of the sun, which makes its own depth
void bg3_box_pipeline(VkPipeline p, const VkGraphicsPipelineCreateInfo *in, int depth_only, int asks);
void bg3_box_pass_gone(VkRenderPass pass); // before the game destroys it
int bg3_box_ready(void); // whether boxes can be drawn at all
// At the end of the pass, with the game's pipeline `last` bound. `n` queries from `first` on, each for as many of the boxes as `count` says, one after the other; binds everything
// of the game's again. 0: not possible with this pipeline, nothing was drawn.
int bg3_box_draw(VkCommandBuffer cb, VkPipeline last, VkBuffer vertices, VkDeviceSize at, VkQueryPool pool, uint32_t first, uint32_t n, const uint32_t *count, const PlacedBox *box, uint32_t slot);
