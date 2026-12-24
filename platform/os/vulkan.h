// What the Vulkan bridge needs from the machine: its driver, and a surface for the whole screen.
#ifndef BG3_PLATFORM_VULKAN_H
#define BG3_PLATFORM_VULKAN_H
#include <vulkan/vulkan.h>

int plat_vk_open(PFN_vkGetInstanceProcAddr *gipa, PFN_vkGetDeviceProcAddr *gdpa); // 0 if there is no driver
extern const char *const plat_vk_surface_ext; // takes the place of VK_KHR_xlib_surface
VkResult plat_vk_create_surface(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, VkSurfaceKHR *out);
// Between 1 and 0, memory that this thread takes is the game's own, and the graphics chip may cache it. Returns 0 if nothing
// comes of that. See platform/switch2/gpu_cache.c.
int plat_vk_gpu_cached(int on);

// Pictures of what the game presents, one every BG3_SHOT_EVERY seconds, as BG3_SHOT_DIR/shot-N.bmp. See vk_shot.c.
VkImageUsageFlags bg3_shot_usage(void); // what the swapchain's images need for that; 0 when it's off
void bg3_shot_swapchain(PFN_vkGetInstanceProcAddr gipa, PFN_vkGetDeviceProcAddr gdpa, VkInstance instance, VkPhysicalDevice pd, VkDevice dev,
                        uint32_t queue_family, VkSwapchainKHR sc, const VkSwapchainCreateInfoKHR *ci);
int bg3_shot_present(VkQueue queue, const VkPresentInfoKHR *pi); // 1: it has waited for the semaphores in `pi`
#endif
