#pragma once
// The pass that draws what can be seen through: fire, smoke, magic, hair, glass; see vk_effects.c.
#include "../../platform/os/vulkan.h"
#include <stdint.h>
typedef struct { // a pipeline of this pass
    uint64_t pipe;
    uint32_t n;                                          // counted from 1, in the order in which they were made
    uint8_t blends, from, to, alpha_from, alpha_to;      // VkBlendFactor of the first attachment
    uint8_t writes_depth, tests_depth, instanced, vertex; // bytes of a vertex and of an instance
} EffectPipe;
typedef struct { const EffectPipe *pipe; uint32_t width; uint8_t in, rate, now; } EffectState; // of a command buffer; in: in this pass; rate: for what is soft, 0: left alone; now: what is set
void bg3_effects_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev, float ns_per_tick);
void bg3_effects_pipeline(VkPipeline p, const VkGraphicsPipelineCreateInfo *in);
const EffectPipe *bg3_effects_about(VkPipeline p); // NULL: isn't of this pass
int bg3_effects_soft(const EffectPipe *p);         // smoke, fire and the like: may be shaded more coarsely
// Around a draw; -1: this frame isn't measured.
int bg3_effects_begin(VkCommandBuffer cb, const EffectState *s, uint32_t vertices, uint32_t instances);
void bg3_effects_end(VkCommandBuffer cb, int draw);
void bg3_effects_frame(void);
