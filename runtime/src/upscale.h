// Another upscaler in place of the game's FSR 2; see upscale.c
#ifndef BG3_UPSCALE_H
#define BG3_UPSCALE_H
#include <vulkan/vulkan.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { VkImage image; VkFormat format; uint32_t wide, high; } Bg3Picture; // no image: there is none
typedef struct {
    VkCommandBuffer cb;
    Bg3Picture colour, depth, motion, reactive, composition; // may be read by compute shaders
    Bg3Picture output;                                       // may be written by them, and stays so
    uint32_t wide, high, to_wide, to_high;                   // drawn, and wanted
    float jitter[2], motion_scale[2];                        // both in points of the picture that was drawn
    float near, far, angle;                                  // of the camera; the angle from top to bottom. Depth is 1 at near and 0 at far
    float ms, exposure, sharp;                               // since the last frame; applied already; 0 to 1, or less for not at all
    int reset;                                               // nothing of the last frame can be used
} Bg3Frame;
// The upscalers. 0: it didn't run, and the game's own must.
int bg3_asr_run(const Bg3Frame *f, VkPhysicalDevice phys, VkDevice dev, PFN_vkGetDeviceProcAddr of_device);
int bg3_fsr3_run(const Bg3Frame *f, VkPhysicalDevice phys, VkDevice dev, PFN_vkGetDeviceProcAddr of_device);

PFN_vkVoidFunction bg3_upscale_function(const char *name, PFN_vkVoidFunction f); // between the game and the driver
void bg3_upscale_features(VkInstance instance, PFN_vkGetInstanceProcAddr of, VkPhysicalDevice phys, VkDeviceCreateInfo *ci); // before vkCreateDevice
void bg3_upscale_device(VkInstance instance, PFN_vkGetInstanceProcAddr of_instance, VkPhysicalDevice phys, VkDevice dev, PFN_vkGetDeviceProcAddr of_device);
int bg3_upscale_wanted(void); // the game's FSR 2 is to be replaced
#ifdef __cplusplus
}
#endif
#endif
