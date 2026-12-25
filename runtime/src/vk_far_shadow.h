// The far shadow map of the sun, drawn only every other frame; see vk_far_shadow.c.
#ifndef BG3_VK_FAR_SHADOW_H
#define BG3_VK_FAR_SHADOW_H
#include <vulkan/vulkan.h>
PFN_vkVoidFunction bg3_vk_far_function(const char *name, PFN_vkVoidFunction driver); // `driver` itself if there is nothing to do
void bg3_vk_far_device(PFN_vkGetInstanceProcAddr gipa, PFN_vkGetDeviceProcAddr gdpa, VkInstance instance, VkPhysicalDevice gpu, VkDevice dev, uint32_t queue_family);
extern volatile int bg3_vk_far_hold; // the bridge times the passes of this frame, so all must be drawn
#endif
