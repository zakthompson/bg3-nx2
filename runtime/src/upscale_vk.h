// What the connections to the upscalers have in common: Vulkan's functions, with one of ours between
#pragma once
#include <vulkan/vulkan.h>
// The library looks at a depth image as if there were no stencil beside it; this one is looked at as what it is
void bg3_upscale_depth(VkImage image, VkFormat format);
void bg3_upscale_of_device(PFN_vkGetDeviceProcAddr of);
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL bg3_upscale_device_function(VkDevice dev, const char *name);
