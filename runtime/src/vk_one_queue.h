#pragma once
#include <vulkan/vulkan.h>
// Shows the game a single queue; see vk_one_queue.c. Gives back `driver` itself for all but the functions that list the queues.
PFN_vkVoidFunction bg3_vk_one_queue(const char *name, PFN_vkVoidFunction driver);
