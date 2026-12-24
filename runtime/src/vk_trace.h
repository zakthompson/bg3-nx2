#pragma once
#include "bg3_cpu.h"
#include <vulkan/vulkan.h>

// The address to give the game for the Vulkan function `name` when it is traced (BG3_VK_TRACE), otherwise 0.
uint64_t vk_trace_wrap(const char *name, const char *trampoline, void *fn);
void vk_trace_present(void); // a frame has ended
void vk_trace_device(PFN_vkGetInstanceProcAddr gipa, PFN_vkGetDeviceProcAddr gdpa, VkInstance instance, VkPhysicalDevice pd, VkDevice dev);
