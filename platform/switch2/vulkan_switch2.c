// The console's own driver, linked into the program, drawing to the whole screen.
#define VK_USE_PLATFORM_VI_NN
#include "../os/vulkan.h"
#include <stdio.h>
#include <switch.h>

const char *const plat_vk_surface_ext = VK_NN_VI_SURFACE_EXTENSION_NAME;

int plat_vk_open(PFN_vkGetInstanceProcAddr *gipa, PFN_vkGetDeviceProcAddr *gdpa) {
    *gipa = vkGetInstanceProcAddr;
    *gdpa = vkGetDeviceProcAddr;
    return 1;
}
int plat_vk_refreshes(int n) { return nwindowSetSwapInterval(nwindowGetDefault(), (u32)n) ? -1 : 0; }
int plat_vk_frame_rate(int fps) {
    // A rate that doesn't divide 60 makes the system change the screen to 120 Hz: a television is black for 2.5 s then (log 416, 24 for conversations).
    // Without that the system rounds 24 to 20 (log 417). So for such a rate vk_buffer.c says for each picture how many refreshes it stays.
    if (60 % fps) return plat_vk_refreshes(60 / fps);
    return nwindowSetFrameRates(nwindowGetDefault(), (u32)fps, (u32)fps, true) ? -1 : 0;
}
int plat_vk_free_images(uint64_t *set) { // only looks; the notification that something has changed belongs to the driver
    Vi2Layer *layer;
    u64 slots = 0;
    if (R_FAILED(nwindowGetVi2Layer(nwindowGetDefault(), &layer)) || R_FAILED(vi2GetLayerAvailability(layer, &slots))) return -1;
    return *set = slots, 0;
}
VkResult plat_vk_create_surface(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, VkSurfaceKHR *out) {
    (void)gipa;
    NWindow *w = nwindowGetDefault();
    Result size = nwindowSetDimensions(w, 1280, 720), rate = nwindowSetFrameRates(w, 60, 60, true);
    VkResult r = vkCreateViSurfaceNN(instance, &(VkViSurfaceCreateInfoNN){.sType = VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN, .window = w}, NULL, out);
    fprintf(stderr, "[vk] window: size 0x%x, frame rates 0x%x, surface %d\n", size, rate, r);
    return r;
}
