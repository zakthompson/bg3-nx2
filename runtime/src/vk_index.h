#pragma once
#include "../../platform/os/vulkan.h"
#include <stdint.h>
// Draws models with their triangles in a better order; see vk_index.c. All of it does nothing with BG3_INDEX_ORDER=0.
typedef struct { struct Indices *of; uint8_t bytes, ours, any_order; } IndexState; // of a command buffer
int bg3_vk_index_on(void);
void bg3_vk_index_device(PFN_vkGetInstanceProcAddr gipa, PFN_vkGetDeviceProcAddr gdpa, VkInstance instance, VkPhysicalDevice gpu, VkDevice dev);
void bg3_vk_index_made(VkBuffer b, const VkBufferCreateInfo *info);
void bg3_vk_index_gone(VkBuffer b); // before it is destroyed
void bg3_vk_index_placed(VkBuffer b, VkDeviceMemory m, VkDeviceSize at);
void bg3_vk_index_mapped(VkDeviceMemory m, void *start_of_memory); // NULL before it is unmapped or freed
void bg3_vk_index_pipeline(VkPipeline p, const VkGraphicsPipelineCreateInfo *info);
int bg3_vk_index_any_order(VkPipeline p); // whether the order of the triangles doesn't matter with it
void bg3_vk_index_bind(IndexState *s, VkBuffer b, VkDeviceSize at, VkIndexType type);
void bg3_vk_index_draw(IndexState *s, VkCommandBuffer cb, uint32_t count, uint32_t instances, uint32_t first);
void bg3_vk_index_frame(void);
// In vk_bridge.c: memory that the graphics chip may cache, where that needs help.
VkResult bg3_vk_alloc_for_models(VkDevice dev, const VkMemoryAllocateInfo *info, VkDeviceMemory *out);
