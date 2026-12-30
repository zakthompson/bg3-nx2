// What the Vulkan bridge needs from the machine: its driver, and a surface for the whole screen.
#ifndef BG3_PLATFORM_VULKAN_H
#define BG3_PLATFORM_VULKAN_H
#include <vulkan/vulkan.h>

int plat_vk_open(PFN_vkGetInstanceProcAddr *gipa, PFN_vkGetDeviceProcAddr *gdpa); // 0 if there is no driver
extern const char *const plat_vk_surface_ext; // takes the place of VK_KHR_xlib_surface
VkResult plat_vk_create_surface(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, VkSurfaceKHR *out);
int plat_vk_frame_rate(int fps); // how long the screen shows each picture, from the next on. 0: it does
int plat_vk_refreshes(int n); // the same for the next picture alone, in refreshes of a screen at 60 Hz
int plat_vk_screen_changed(void); // 1, once: docked or taken out, or the screen has another rate, so that has to be set again
int plat_vk_free_images(uint64_t *set); // a bit for each image that the screen doesn't need. 0: it's known
// Between 1 and 0, memory that this thread takes is the game's own, and the graphics chip may cache it. Returns 0 if nothing
// comes of that. See platform/switch2/gpu_cache.c.
int plat_vk_gpu_cached(int on);

// Pictures of what the game presents, one every BG3_SHOT_EVERY seconds, as BG3_SHOT_DIR/shot-N.bmp. See vk_shot.c.
VkImageUsageFlags bg3_shot_usage(void); // what the swapchain's images need for that; 0 when it's off
void bg3_shot_swapchain(PFN_vkGetInstanceProcAddr gipa, PFN_vkGetDeviceProcAddr gdpa, VkInstance instance, VkPhysicalDevice pd, VkDevice dev,
                        uint32_t queue_family, VkSwapchainKHR sc, const VkSwapchainCreateInfoKHR *ci);
void bg3_shot_film(void); // films the next four seconds; from any thread
// If this isn't NULL, it waits for the semaphores in `pi`, and presenting must wait for the one it returns instead.
const VkSemaphore *bg3_shot_present(VkQueue queue, const VkPresentInfoKHR *pi);

// The frame rate in a corner of the picture, with BG3_SHOW_FPS=1. See vk_fps.c.
VkImageUsageFlags bg3_fps_usage(void);
void bg3_fps_swapchain(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev, uint32_t queue_family, VkSwapchainKHR sc, const VkSwapchainCreateInfoKHR *ci);
void bg3_fps_destroy_swapchain(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev, VkSwapchainKHR sc);
const VkSemaphore *bg3_fps_present(VkQueue queue, const VkPresentInfoKHR *pi); // as above
#endif
