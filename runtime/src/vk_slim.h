#pragma once
#include "../../platform/os/vulkan.h"
PFN_vkVoidFunction bg3_vk_slim_function(const char *name, PFN_vkVoidFunction host); // directly before the driver, so that everybody else sees what the game asked for
