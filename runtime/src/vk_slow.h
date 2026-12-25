#pragma once
#include <vulkan/vulkan.h>
// For tests on the Mac: puts the limits of the console's driver in front of the Mac's. See vk_slow.c.
int bg3_vk_slow_on(void);
PFN_vkVoidFunction bg3_vk_slow_function(const char *name, PFN_vkVoidFunction driver); // `driver` itself if there is nothing to do
