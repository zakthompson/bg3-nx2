// MoltenVK, drawing to a surface that no one sees. BG3_MOLTENVK names the library; tools/env.sh sets it.
#define VK_USE_PLATFORM_METAL_EXT
#include "../os/vulkan.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

const char *const plat_vk_surface_ext = "VK_EXT_headless_surface";

int plat_vk_open(PFN_vkGetInstanceProcAddr *gipa, PFN_vkGetDeviceProcAddr *gdpa) {
    const char *path = getenv("BG3_MOLTENVK");
    void *lib = path ? dlopen(path, RTLD_NOW | RTLD_LOCAL) : NULL;
    if (!lib) {
        fprintf(stderr, "[vk] no MoltenVK: %s\n", path ? dlerror() : "BG3_MOLTENVK isn't set");
        return 0;
    }
    *gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
    *gdpa = (PFN_vkGetDeviceProcAddr)dlsym(lib, "vkGetDeviceProcAddr");
    return *gipa && *gdpa;
}

int plat_vk_frame_rate(int fps) { (void)fps; return -1; } // there is no screen
int plat_vk_refreshes(int n) { (void)n; return -1; }
int plat_vk_screen_changed(void) { return 0; }
int plat_vk_free_images(uint64_t *set) { (void)set; return -1; }
VkResult plat_vk_create_surface(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, VkSurfaceKHR *out) {
    PFN_vkCreateHeadlessSurfaceEXT create = (PFN_vkCreateHeadlessSurfaceEXT)gipa(instance, "vkCreateHeadlessSurfaceEXT");
    if (!create) return VK_ERROR_EXTENSION_NOT_PRESENT;
    return create(instance, &(VkHeadlessSurfaceCreateInfoEXT){.sType = VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT}, NULL, out);
}
int plat_vk_gpu_cached(int on) { (void)on; return 0; }
