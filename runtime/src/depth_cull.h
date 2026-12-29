#pragma once
// Depth images that the driver can keep its table of hidden blocks for; see depth_cull.c.
#include <vulkan/vulkan.h>
PFN_vkVoidFunction bg3_depth_cull_function(const char *name, PFN_vkVoidFunction f);
