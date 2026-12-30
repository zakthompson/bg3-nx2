// Arm's Accuracy Super Resolution (MIT, github.com/arm/accuracy-super-resolution-generic-library) for upscale.c: FSR 2 with its large steps
// drawn instead of computed and with 16 bits. Built by tools/build_upscalers.sh if the library is there.
//
//   BG3_ASR=1 to 4   Arm's own settings: quality, balanced, performance (3, unless set), ultra performance
#include "upscale.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "host/ffxm_fsr2.h"
#include "host/backends/vk/ffxm_vk.h"
using namespace arm;

#ifdef __APPLE__
static struct {
    PFN_vkGetPhysicalDeviceFeatures2 features;
    PFN_vkGetPhysicalDeviceProperties2 properties;
    PFN_vkGetPhysicalDeviceMemoryProperties memory;
    PFN_vkEnumerateDeviceExtensionProperties extensions;
    PFN_vkGetDeviceProcAddr of_device;
    PFN_vkCmdSetViewport viewport;
    PFN_vkCmdSetScissor scissor;
} g_vk;
extern "C" {
void bg3_vulkan_by_name(VkInstance i, PFN_vkGetInstanceProcAddr of) {
#define OF(to, name) *(PFN_vkVoidFunction *)&g_vk.to = of(i, name)
    OF(features, "vkGetPhysicalDeviceFeatures2"), OF(properties, "vkGetPhysicalDeviceProperties2"), OF(memory, "vkGetPhysicalDeviceMemoryProperties");
    OF(extensions, "vkEnumerateDeviceExtensionProperties"), OF(of_device, "vkGetDeviceProcAddr"), OF(viewport, "vkCmdSetViewport"), OF(scissor, "vkCmdSetScissor");
#undef OF
}
VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFeatures2(VkPhysicalDevice p, VkPhysicalDeviceFeatures2 *o) { g_vk.features(p, o); }
VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceProperties2(VkPhysicalDevice p, VkPhysicalDeviceProperties2 *o) { g_vk.properties(p, o); }
VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice p, VkPhysicalDeviceMemoryProperties *o) { g_vk.memory(p, o); }
VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateDeviceExtensionProperties(VkPhysicalDevice p, const char *l, uint32_t *n, VkExtensionProperties *o) { return g_vk.extensions(p, l, n, o); }
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice d, const char *n) { return g_vk.of_device(d, n); }
VKAPI_ATTR void VKAPI_CALL vkCmdSetViewport(VkCommandBuffer c, uint32_t f, uint32_t n, const VkViewport *v) { g_vk.viewport(c, f, n, v); }
VKAPI_ATTR void VKAPI_CALL vkCmdSetScissor(VkCommandBuffer c, uint32_t f, uint32_t n, const VkRect2D *r) { g_vk.scissor(c, f, n, r); }
}
#endif

static PFN_vkGetDeviceProcAddr g_of_device;
static PFN_vkCreateImageView g_view;
static VkImage g_depth; // with a stencil beside the depth: the library would look at it as if there were none
static VkFormat g_depth_format;
static VKAPI_ATTR VkResult VKAPI_CALL view(VkDevice dev, const VkImageViewCreateInfo *in, const VkAllocationCallbacks *a, VkImageView *out) {
    VkImageViewCreateInfo with = *in;
    if (in->image == g_depth) with.format = g_depth_format, with.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    return g_view(dev, &with, a, out);
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL of_device(VkDevice dev, const char *name) {
    const PFN_vkVoidFunction f = g_of_device(dev, name);
    if (!strcmp(name, "vkCreateImageView")) return g_view = (PFN_vkCreateImageView)f, (PFN_vkVoidFunction)view;
    return f;
}
static FfxmSurfaceFormat format_of(VkFormat f) {
    switch (f) {
    case VK_FORMAT_B10G11R11_UFLOAT_PACK32: return FFXM_SURFACE_FORMAT_R11G11B10_FLOAT;
    case VK_FORMAT_R16G16B16A16_SFLOAT: return FFXM_SURFACE_FORMAT_R16G16B16A16_FLOAT;
    case VK_FORMAT_R16G16_SFLOAT: return FFXM_SURFACE_FORMAT_R16G16_FLOAT;
    case VK_FORMAT_R8_UNORM: return FFXM_SURFACE_FORMAT_R8_UNORM;
    case VK_FORMAT_D32_SFLOAT: case VK_FORMAT_D32_SFLOAT_S8_UINT: case VK_FORMAT_R32_SFLOAT: return FFXM_SURFACE_FORMAT_R32_FLOAT;
    default: return FFXM_SURFACE_FORMAT_UNKNOWN;
    }
}
static FfxmResource resource(const Bg3Picture &p, int depth, int output) {
    FfxmResourceDescription d = {};
    d.type = FFXM_RESOURCE_TYPE_TEXTURE2D, d.format = format_of(p.format), d.width = p.wide, d.height = p.high, d.depth = 1, d.mipCount = 1;
    d.flags = FFXM_RESOURCE_FLAGS_NONE, d.usage = depth ? FFXM_RESOURCE_USAGE_DEPTHTARGET : output ? FFXM_RESOURCE_USAGE_RENDERTARGET : FFXM_RESOURCE_USAGE_READ_ONLY;
    return ffxmGetResourceVK((void *)p.image, d, nullptr, output ? FFXM_RESOURCE_STATE_UNORDERED_ACCESS : FFXM_RESOURCE_STATE_COMPUTE_READ);
}
static void message(FfxmMsgType, const wchar_t *text) { fprintf(stderr, "[upscale] ASR: %ls\n", text); }

int bg3_asr_run(const Bg3Frame *f, VkPhysicalDevice phys, VkDevice dev, PFN_vkGetDeviceProcAddr of) {
    static FfxmInterface with;
    static FfxmFsr2Context *now, *before; // the last one is kept until no picture that uses it is being drawn
    static uint32_t to[2], most[2], age;
    static const char *what;
    FfxmErrorCode e = FFXM_OK;
    if (!format_of(f->colour.format) || !format_of(f->output.format) || !format_of(f->motion.format)) {
        fprintf(stderr, "[upscale] ASR: formats %d, %d, %d\n", f->colour.format, f->motion.format, f->output.format);
        return 0;
    }
    if (!with.scratchBuffer) {
        static VkDeviceContext device;
        g_of_device = of, device.vkDevice = dev, device.vkPhysicalDevice = phys, device.vkDeviceProcAddr = of_device;
        const size_t size = ffxmGetScratchMemorySizeVK(phys, 2);
        void *mem = calloc(1, size);
        if (!mem || (e = ffxmGetInterfaceVK(&with, ffxmGetDeviceVK(&device), mem, size, 2))) { fprintf(stderr, "[upscale] ASR: no interface, 0x%x\n", e); return 0; }
        fprintf(stderr, "[upscale] ASR: %zu KiB beside the images\n", size >> 10);
    }
    if (before && ++age > 30) ffxmFsr2ContextDestroy(before), free(before), before = nullptr;
    if (now && (to[0] != f->to_wide || to[1] != f->to_high || f->wide > most[0] || f->high > most[1])) {
        if (before) return 0; // twice within a second
        before = now, now = nullptr, age = 0;
    }
    g_depth = f->depth.image, g_depth_format = f->depth.format;
    if (!now) {
        const char *q = getenv("BG3_ASR");
        const int quality = q && atoi(q) >= 1 && atoi(q) <= 4 ? atoi(q) : 3;
        static const char *const name[4] = {"quality", "balanced", "performance", "ultra performance"};
        FfxmFsr2ContextDescription d = {};
        to[0] = f->to_wide, to[1] = f->to_high;
        most[0] = (f->to_wide * 5 + 5) / 6, most[1] = (f->to_high * 5 + 5) / 6; // the largest size there is, 1067x600 for 1280x720
        if (most[0] < f->wide) most[0] = f->wide;
        if (most[1] < f->high) most[1] = f->high;
        d.qualityMode = (FfxmFsr2ShaderQualityMode)quality, what = name[quality - 1];
        d.flags = FFXM_FSR2_ENABLE_HIGH_DYNAMIC_RANGE | FFXM_FSR2_ENABLE_DEPTH_INVERTED | FFXM_FSR2_ENABLE_AUTO_EXPOSURE | FFXM_FSR2_ENABLE_DYNAMIC_RESOLUTION;
        d.maxRenderSize = {most[0], most[1]}, d.displaySize = {to[0], to[1]}, d.backendInterface = with, d.fpMessage = message;
        now = (FfxmFsr2Context *)calloc(1, sizeof *now);
        if (!now || (e = ffxmFsr2ContextCreate(now, &d))) {
            fprintf(stderr, "[upscale] ASR: not made, 0x%x\n", e);
            free(now), now = nullptr;
            return 0;
        }
        fprintf(stderr, "[upscale] ASR, %s: up to %ux%u, to %ux%u\n", what, most[0], most[1], to[0], to[1]);
    }
    FfxmFsr2DispatchDescription d = {};
    d.commandList = ffxmGetCommandListVK(f->cb);
    d.color = resource(f->colour, 0, 0), d.depth = resource(f->depth, 1, 0), d.motionVectors = resource(f->motion, 0, 0), d.output = resource(f->output, 0, 1);
    if (f->reactive.image) d.reactive = resource(f->reactive, 0, 0);
    if (f->composition.image) d.transparencyAndComposition = resource(f->composition, 0, 0);
    d.jitterOffset = {f->jitter[0], f->jitter[1]}, d.motionVectorScale = {f->motion_scale[0], f->motion_scale[1]}, d.renderSize = {f->wide, f->high};
    d.enableSharpening = f->sharp >= 0, d.sharpness = f->sharp, d.frameTimeDelta = f->ms, d.preExposure = f->exposure, d.reset = f->reset;
    d.cameraNear = f->near, d.cameraFar = f->far, d.cameraFovAngleVertical = f->angle, d.viewSpaceToMetersFactor = 1;
    if ((e = ffxmFsr2ContextDispatch(now, &d))) { fprintf(stderr, "[upscale] ASR: a frame failed, 0x%x\n", e); return 0; }
    return 1;
}
