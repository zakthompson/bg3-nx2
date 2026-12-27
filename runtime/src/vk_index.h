#pragma once
#include "../../platform/os/vulkan.h"
#include <stdint.h>
// Draws models with their triangles in a better order, and with fewer of them in shadow maps; see vk_index.c. All of it does
// nothing with BG3_INDEX_ORDER=0.
typedef struct { // of a command buffer
    struct Indices *of;
    uint64_t pipeline;            // what bg3_vk_index_about says of it
    uint8_t bytes, ours, shadow;  // shadow: this pass draws a shadow map
    struct { uint64_t buffer, at; } vertices[8];
} IndexState;
int bg3_vk_index_on(void);
void bg3_vk_index_device(PFN_vkGetInstanceProcAddr gipa, PFN_vkGetDeviceProcAddr gdpa, VkInstance instance, VkPhysicalDevice gpu, VkDevice dev);
void bg3_vk_index_made(VkBuffer b, const VkBufferCreateInfo *info);
void bg3_vk_index_gone(VkBuffer b); // before it is destroyed
void bg3_vk_index_placed(VkBuffer b, VkDeviceMemory m, VkDeviceSize at);
void bg3_vk_index_mapped(VkDeviceMemory m, void *start_of_memory); // NULL before it is freed
void *bg3_vk_index_start(VkDeviceMemory m); // of mapped memory; NULL: not known
void bg3_vk_index_pipeline(VkPipeline p, const VkGraphicsPipelineCreateInfo *info);
uint64_t bg3_vk_index_about(VkPipeline p); // whether the order of the triangles doesn't matter with it, and where it finds positions
void bg3_vk_index_bind(IndexState *s, VkBuffer b, VkDeviceSize at, VkIndexType type);
void bg3_vk_index_vertices(IndexState *s, uint32_t first, uint32_t count, const VkBuffer *b, const VkDeviceSize *at);
// Before a draw; returns how many indices to draw.
uint32_t bg3_vk_index_draw(IndexState *s, VkCommandBuffer cb, uint32_t count, uint32_t instances, uint32_t first, int32_t vertex, uint32_t first_instance);
uint64_t bg3_vk_index_which(const IndexState *s, uint32_t first, int32_t vertex, uint32_t instances, uint32_t first_instance, float *place); // see there
void bg3_vk_index_frame(void);
// In vk_bridge.c: memory that the graphics chip may cache, where that needs help.
VkResult bg3_vk_alloc_for_models(VkDevice dev, const VkMemoryAllocateInfo *info, VkDeviceMemory *out);
