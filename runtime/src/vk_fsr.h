#pragma once
#include <vulkan/vulkan.h>
// BG3_QUICK_FSR=1: the largest step of FSR 2 with fewer reads; see vk_fsr.c
int bg3_fsr_wanted(void);
void bg3_fsr_shader(PFN_vkCreateShaderModule create, VkDevice dev, const VkShaderModuleCreateInfo *in, VkShaderModule made); // each one that the game makes
void bg3_fsr_pipeline(PFN_vkCreateComputePipelines create, VkDevice dev, VkPipelineCache cache, const VkComputePipelineCreateInfo *in, VkPipeline made); // likewise
VkPipeline bg3_fsr_instead(VkPipeline p); // what to bind for this one of the game
