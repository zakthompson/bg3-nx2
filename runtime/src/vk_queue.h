#pragma once
#include <vulkan/vulkan.h>
// Sends the game's small uploads along with its next large submission; see vk_queue.c. Does nothing without BG3_MERGE_UPLOADS=1.
void bg3_vk_queue_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev);
PFN_vkVoidFunction bg3_vk_queue_function(const char *name, PFN_vkVoidFunction driver); // `driver` itself if there is nothing to do
int bg3_vk_queue_on(void);
// Around what else uses the queue: a thread that waits for its upload may submit at any time, not only when the game would.
void bg3_vk_queue_lock(void);
void bg3_vk_queue_unlock(void);
