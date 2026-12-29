#pragma once
#include "../../platform/os/vulkan.h"
#include <stdint.h>
// Draws models with their triangles in a better order, and with fewer of them in shadow maps; see vk_index.c. All of it does
// nothing with BG3_INDEX_ORDER=0.
typedef struct { // of a command buffer
    struct Indices *of;
    uint64_t pipeline;            // what bg3_vk_index_about says of it
    uint8_t bytes, ours, shadow;  // shadow: this pass draws a shadow map
    uint8_t order, first;         // order: 1: the pass with the depth alone, 2: that with the picture, 0: any other; first: no draw yet since the last bind
    uint8_t timed;                // the order, whether it is used or not (BG3_PASS_TIME)
    uint32_t binds;
    uint64_t since;
    uint32_t place, next;         // how much was bound in such a pass, and where in that of the last frame the next is expected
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
void bg3_vk_index_pass(IndexState *s, int order); // a pass begins
void bg3_vk_index_pass_ends(IndexState *s);
void bg3_vk_index_drawn(IndexState *s, uint64_t model); // of a draw in a pass with an order
// Before a draw; returns how many indices to draw.
uint32_t bg3_vk_index_draw(IndexState *s, VkCommandBuffer cb, uint32_t count, uint32_t instances, uint32_t first, int32_t vertex, uint32_t first_instance);
typedef struct { float row[3][4]; } Placement; // of an instance: a point p in the model is at row[i][0..2] * p + row[i][3], counted from the camera
// `to` gets the placements of the instances, of the first `room` if there are more.
uint64_t bg3_vk_index_model(const IndexState *s, uint32_t first, int32_t vertex); // the same for every draw of a model, in any pass; 0: not known
uint64_t bg3_vk_index_which(const IndexState *s, uint32_t first, int32_t vertex, uint32_t instances, uint32_t first_instance, Placement *to, uint32_t room); // see there
// The box around a model, in its own coordinates: low, then high. 1: known; 0: not yet, or never (then its vertices can't be read).
enum { MODEL_PARTS = 16 };
typedef struct { float low[3], high[3]; uint8_t parts, part[MODEL_PARTS][6]; } ModelBox; // the parts: low and high in 255ths of the whole box, never too small
int bg3_vk_index_box(const IndexState *s, uint32_t first, uint32_t count, int32_t vertex, ModelBox *box);
int bg3_vk_index_known(uint64_t buffer); // a buffer that is there now
const uint8_t *bg3_vk_index_bytes(uint64_t buffer, uint64_t *size); // where the processor finds an index, vertex or uniform buffer; NULL: not known
void bg3_vk_index_frame(void);
// In vk_bridge.c: memory that the graphics chip may cache, where that needs help.
VkResult bg3_vk_alloc_for_models(VkDevice dev, const VkMemoryAllocateInfo *info, VkDeviceMemory *out);
