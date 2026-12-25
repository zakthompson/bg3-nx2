#pragma once
#include <vulkan/vulkan.h>
// vkWaitForFences made of vkGetFenceStatus; see vk_wait.c.
VkResult bg3_vk_wait(PFN_vkGetFenceStatus status, VkDevice d, uint32_t n, const VkFence *f, VkBool32 all, uint64_t timeout);
