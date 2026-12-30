// See upscale_vk.h. On the Mac also Vulkan's functions by their names, which the libraries call and which there is nothing to link for
#include "upscale_vk.h"
#include <cstring>

#ifdef __APPLE__
static struct {
    PFN_vkGetPhysicalDeviceFeatures2 features;
    PFN_vkGetPhysicalDeviceProperties2 properties;
    PFN_vkGetPhysicalDeviceFeatures features1;
    PFN_vkGetPhysicalDeviceProperties properties1;
    PFN_vkGetPhysicalDeviceMemoryProperties memory;
    PFN_vkEnumerateDeviceExtensionProperties extensions;
    PFN_vkGetDeviceProcAddr of_device;
    PFN_vkCmdSetViewport viewport;
    PFN_vkCmdSetScissor scissor;
    PFN_vkCreateBuffer buffer;
} g_vk;
extern "C" {
void bg3_vulkan_by_name(VkInstance i, PFN_vkGetInstanceProcAddr of) {
#define OF(to, name) *(PFN_vkVoidFunction *)&g_vk.to = of(i, name)
    OF(features, "vkGetPhysicalDeviceFeatures2"), OF(properties, "vkGetPhysicalDeviceProperties2"), OF(memory, "vkGetPhysicalDeviceMemoryProperties");
    OF(features1, "vkGetPhysicalDeviceFeatures"), OF(properties1, "vkGetPhysicalDeviceProperties");
    OF(extensions, "vkEnumerateDeviceExtensionProperties"), OF(of_device, "vkGetDeviceProcAddr"), OF(viewport, "vkCmdSetViewport"), OF(scissor, "vkCmdSetScissor"), OF(buffer, "vkCreateBuffer");
#undef OF
}
VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFeatures2(VkPhysicalDevice p, VkPhysicalDeviceFeatures2 *o) { g_vk.features(p, o); }
VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceProperties2(VkPhysicalDevice p, VkPhysicalDeviceProperties2 *o) { g_vk.properties(p, o); }
VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFeatures(VkPhysicalDevice p, VkPhysicalDeviceFeatures *o) { g_vk.features1(p, o); }
VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceProperties(VkPhysicalDevice p, VkPhysicalDeviceProperties *o) { g_vk.properties1(p, o); }
VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice p, VkPhysicalDeviceMemoryProperties *o) { g_vk.memory(p, o); }
VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateDeviceExtensionProperties(VkPhysicalDevice p, const char *l, uint32_t *n, VkExtensionProperties *o) { return g_vk.extensions(p, l, n, o); }
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice d, const char *n) { return g_vk.of_device(d, n); }
VKAPI_ATTR void VKAPI_CALL vkCmdSetViewport(VkCommandBuffer c, uint32_t f, uint32_t n, const VkViewport *v) { g_vk.viewport(c, f, n, v); }
VKAPI_ATTR VkResult VKAPI_CALL vkCreateBuffer(VkDevice d, const VkBufferCreateInfo *i, const VkAllocationCallbacks *a, VkBuffer *o) { return g_vk.buffer(d, i, a, o); }
VKAPI_ATTR void VKAPI_CALL vkCmdSetScissor(VkCommandBuffer c, uint32_t f, uint32_t n, const VkRect2D *r) { g_vk.scissor(c, f, n, r); }
}
#endif

static PFN_vkGetDeviceProcAddr g_of_device;
static PFN_vkCreateImageView g_view;
static PFN_vkCreateDescriptorPool g_pool;
static VkImage g_depth; // with a stencil beside the depth: the library would look at it as if there were none
static VkFormat g_depth_format;
static VKAPI_ATTR VkResult VKAPI_CALL view(VkDevice dev, const VkImageViewCreateInfo *in, const VkAllocationCallbacks *a, VkImageView *out) {
    VkImageViewCreateInfo with = *in;
    if (in->image == g_depth) with.format = g_depth_format, with.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    return g_view(dev, &with, a, out);
}
void bg3_upscale_depth(VkImage image, VkFormat format) { g_depth = image, g_depth_format = format; }
void bg3_upscale_of_device(PFN_vkGetDeviceProcAddr of) { g_of_device = of; }
// Both libraries ask for room for every image they could know in every step of every frame, millions; and the driver takes the memory for it. Their
// steps have up to 14 of a kind, and there are fewer than 1000 sets
static VKAPI_ATTR VkResult VKAPI_CALL pool(VkDevice dev, const VkDescriptorPoolCreateInfo *in, const VkAllocationCallbacks *a, VkDescriptorPool *out) {
    VkDescriptorPoolCreateInfo with = *in;
    VkDescriptorPoolSize sizes[16];
    const uint32_t most = 1536;
    if (in->poolSizeCount > 16) return g_pool(dev, in, a, out);
    if (with.maxSets > most) with.maxSets = most;
    for (uint32_t i = 0; i < in->poolSizeCount; i++) {
        sizes[i] = in->pPoolSizes[i];
        if (sizes[i].descriptorCount > most * 8) sizes[i].descriptorCount = most * 8;
    }
    with.pPoolSizes = sizes;
    return g_pool(dev, &with, a, out);
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL bg3_upscale_device_function(VkDevice dev, const char *name) {
    PFN_vkVoidFunction f = g_of_device(dev, name);
    const size_t n = strlen(name);
    char plain[128];
    if (!f && n > 3 && n < sizeof plain && !strcmp(name + n - 3, "KHR")) { // a part of Vulkan by now, and the game didn't ask for the extension
        memcpy(plain, name, n - 3), plain[n - 3] = 0;
        f = g_of_device(dev, plain);
    }
    if (!strcmp(name, "vkCreateImageView")) return g_view = (PFN_vkCreateImageView)f, (PFN_vkVoidFunction)view;
    if (!strcmp(name, "vkCreateDescriptorPool")) return g_pool = (PFN_vkCreateDescriptorPool)f, (PFN_vkVoidFunction)pool;
    return f;
}
