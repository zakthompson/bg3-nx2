#pragma once
// Finished pictures wait for their turn on the screen, and how long each really stays there; see vk_buffer.c.
#include "../../platform/os/vulkan.h"
uint32_t bg3_buffer_images(uint32_t asked); // how many pictures the screen's chain needs
int bg3_buffer_holds(int cap); // with every picture: 1 if the screen holds the rate, so that nobody has to sleep for it
// The measuring. The first adds what the device needs: returns the new number of extensions, and puts its features before *next.
uint32_t bg3_shown_device(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, VkPhysicalDevice pd, const char **exts, uint32_t n, uint32_t room, const void **next);
void bg3_shown_swapchain(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev, VkSwapchainKHR sc); 
void bg3_shown_destroy(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev, VkSwapchainKHR sc);
const VkPresentInfoKHR *bg3_shown_present(const VkPresentInfoKHR *pi); // what to present instead
