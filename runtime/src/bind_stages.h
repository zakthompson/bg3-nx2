#pragma once
// Binds descriptor sets only for the stages that the game's pipelines have; see bind_stages.c.
#include <vulkan/vulkan.h>
void bg3_bind_stages_pipelines(uint32_t n, const VkGraphicsPipelineCreateInfo *info); // before they are made
PFN_vkVoidFunction bg3_bind_stages_function(const char *name, PFN_vkVoidFunction f);
void bg3_bind_stages_device(PFN_vkGetInstanceProcAddr of_instance, PFN_vkGetDeviceProcAddr of_device, VkInstance instance, VkDevice dev); // once it is there
void bg3_bind_stages_frame(void);
