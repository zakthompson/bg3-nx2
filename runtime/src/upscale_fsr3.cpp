// The upscaler of FSR 3.1, from AMD's FidelityFX SDK 1.1.4 (MIT), for upscale.c. Not its frames in between: only the picture is made larger.
// Built by tools/build_upscalers.sh if the SDK is there; its shaders come from tools/make_fsr3_shaders.py.
//
//   BG3_FSR3_HALF=0   without the shaders that count with 16 bits
#include "upscale.h"
#include "upscale_vk.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <FidelityFX/host/ffx_fsr3upscaler.h>
#include <FidelityFX/host/backends/vk/ffx_vk.h>

static FfxSurfaceFormat format_of(VkFormat f) {
    switch (f) {
    case VK_FORMAT_B10G11R11_UFLOAT_PACK32: return FFX_SURFACE_FORMAT_R11G11B10_FLOAT;
    case VK_FORMAT_R16G16B16A16_SFLOAT: return FFX_SURFACE_FORMAT_R16G16B16A16_FLOAT;
    case VK_FORMAT_R16G16_SFLOAT: return FFX_SURFACE_FORMAT_R16G16_FLOAT;
    case VK_FORMAT_R8_UNORM: return FFX_SURFACE_FORMAT_R8_UNORM;
    case VK_FORMAT_D32_SFLOAT: case VK_FORMAT_D32_SFLOAT_S8_UINT: case VK_FORMAT_R32_SFLOAT: return FFX_SURFACE_FORMAT_R32_FLOAT;
    default: return FFX_SURFACE_FORMAT_UNKNOWN;
    }
}
static FfxResource resource(const Bg3Picture &p, int depth, int output) {
    FfxResourceDescription d = {};
    d.type = FFX_RESOURCE_TYPE_TEXTURE2D, d.format = format_of(p.format), d.width = p.wide, d.height = p.high, d.depth = 1, d.mipCount = 1;
    d.flags = FFX_RESOURCE_FLAGS_NONE, d.usage = depth ? FFX_RESOURCE_USAGE_DEPTHTARGET : output ? FFX_RESOURCE_USAGE_UAV : FFX_RESOURCE_USAGE_READ_ONLY;
    return ffxGetResourceVK((void *)p.image, d, nullptr, output ? FFX_RESOURCE_STATE_UNORDERED_ACCESS : FFX_RESOURCE_STATE_COMPUTE_READ);
}
static void message(FfxMsgType, const wchar_t *text) { fprintf(stderr, "[upscale] FSR 3: %ls\n", text); }

// For the frames in between, which there are none of
FfxErrorCode ffxSetFrameGenerationConfigToSwapchainVK(FfxFrameGenerationConfig const *) { return FFX_ERROR_INVALID_ARGUMENT; }

static FfxErrorCode (*g_able)(FfxInterface *, FfxDeviceCapabilities *);
static FfxErrorCode able(FfxInterface *i, FfxDeviceCapabilities *to) {
    const FfxErrorCode e = g_able(i, to);
    const char *h = getenv("BG3_FSR3_HALF");
    if (h && !atoi(h)) to->fp16Supported = false;
    return e;
}
// The upscaler, and three images that AMD keeps outside of it, as its frames in between need them too
struct Own {
    FfxFsr3UpscalerContext context;
    FfxUInt32 id;
    FfxResourceInternal shared[3];
    uint32_t to[2], most[2];
};
static FfxInterface g_with;
static void end(Own *o) {
    ffxFsr3UpscalerContextDestroy(&o->context);
    for (int i = 0; i < 3; i++) g_with.fpDestroyResource(&g_with, o->shared[i], o->id);
    g_with.fpDestroyBackendContext(&g_with, o->id);
    free(o);
}
static Own *make(const Bg3Frame *f) {
    Own *o = (Own *)calloc(1, sizeof *o);
    if (!o) return nullptr;
    o->to[0] = f->to_wide, o->to[1] = f->to_high;
    o->most[0] = f->to_wide < 1280 ? f->to_wide : 1280, o->most[1] = f->to_high < 720 ? f->to_high : 720; // the largest size that render_size.c has
    if (o->most[0] < f->wide) o->most[0] = f->wide;
    if (o->most[1] < f->high) o->most[1] = f->high;
    FfxFsr3UpscalerContextDescription d = {};
    d.flags = FFX_FSR3UPSCALER_ENABLE_HIGH_DYNAMIC_RANGE | FFX_FSR3UPSCALER_ENABLE_DEPTH_INVERTED | FFX_FSR3UPSCALER_ENABLE_AUTO_EXPOSURE | FFX_FSR3UPSCALER_ENABLE_DYNAMIC_RESOLUTION;
    d.maxRenderSize = {o->most[0], o->most[1]}, d.maxUpscaleSize = {o->to[0], o->to[1]}, d.fpMessage = message, d.backendInterface = g_with;
    FfxErrorCode e = ffxFsr3UpscalerContextCreate(&o->context, &d);
    if (e) {
        fprintf(stderr, "[upscale] FSR 3: not made, 0x%x\n", (unsigned)e);
        free(o);
        return nullptr;
    }
    FfxFsr3UpscalerSharedResourceDescriptions s = {};
    if (!(e = ffxFsr3UpscalerGetSharedResourceDescriptions(&o->context, &s)) && !(e = g_with.fpCreateBackendContext(&g_with, FFX_EFFECT_SHAREDRESOURCES, nullptr, &o->id))) {
        const FfxCreateResourceDescription *const of[3] = {&s.dilatedDepth, &s.dilatedMotionVectors, &s.reconstructedPrevNearestDepth};
        for (int i = 0; i < 3 && !e; i++) e = g_with.fpCreateResource(&g_with, of[i], o->id, &o->shared[i]);
    }
    if (e) { // what there is stays; this doesn't come again
        fprintf(stderr, "[upscale] FSR 3: its images weren't made, 0x%x\n", (unsigned)e);
        return nullptr;
    }
    fprintf(stderr, "[upscale] FSR 3: up to %ux%u, to %ux%u\n", o->most[0], o->most[1], o->to[0], o->to[1]);
    return o;
}
int bg3_fsr3_run(const Bg3Frame *f, VkPhysicalDevice phys, VkDevice dev, PFN_vkGetDeviceProcAddr of) {
    static Own *now, *before; // the last one is kept until no picture that uses it is being drawn
    static uint32_t age;
    FfxErrorCode e = FFX_OK;
    if (format_of(f->colour.format) == FFX_SURFACE_FORMAT_UNKNOWN || format_of(f->output.format) == FFX_SURFACE_FORMAT_UNKNOWN || format_of(f->motion.format) == FFX_SURFACE_FORMAT_UNKNOWN) {
        fprintf(stderr, "[upscale] FSR 3: formats %d, %d, %d\n", f->colour.format, f->motion.format, f->output.format);
        return 0;
    }
    if (!g_with.scratchBuffer) {
        static VkDeviceContext device;
        bg3_upscale_of_device(of), device.vkDevice = dev, device.vkPhysicalDevice = phys, device.vkDeviceProcAddr = bg3_upscale_device_function;
        const size_t size = ffxGetScratchMemorySizeVK(phys, 4); // two at a time, with their images
        void *mem = calloc(1, size);
        if (!mem || (e = ffxGetInterfaceVK(&g_with, ffxGetDeviceVK(&device), mem, size, 4))) {
            fprintf(stderr, "[upscale] FSR 3: no interface, 0x%x\n", (unsigned)e);
            return 0;
        }
        g_able = g_with.fpGetDeviceCapabilities, g_with.fpGetDeviceCapabilities = able;
        fprintf(stderr, "[upscale] FSR 3: %zu KiB beside the images\n", size >> 10);
    }
    if (before && ++age > 30) end(before), before = nullptr;
    if (now && (now->to[0] != f->to_wide || now->to[1] != f->to_high || f->wide > now->most[0] || f->high > now->most[1])) {
        if (before) return 0; // twice within a second
        before = now, now = nullptr, age = 0;
    }
    bg3_upscale_depth(f->depth.image, f->depth.format);
    if (!now && !(now = make(f))) return 0;
    FfxFsr3UpscalerDispatchDescription d = {};
    d.commandList = ffxGetCommandListVK(f->cb);
    d.color = resource(f->colour, 0, 0), d.depth = resource(f->depth, 1, 0), d.motionVectors = resource(f->motion, 0, 0), d.output = resource(f->output, 0, 1);
    if (f->reactive.image) d.reactive = resource(f->reactive, 0, 0);
    if (f->composition.image) d.transparencyAndComposition = resource(f->composition, 0, 0);
    d.dilatedDepth = g_with.fpGetResource(&g_with, now->shared[0]), d.dilatedMotionVectors = g_with.fpGetResource(&g_with, now->shared[1]);
    d.reconstructedPrevNearestDepth = g_with.fpGetResource(&g_with, now->shared[2]);
    d.jitterOffset = {f->jitter[0], f->jitter[1]}, d.motionVectorScale = {f->motion_scale[0], f->motion_scale[1]}, d.renderSize = {f->wide, f->high}, d.upscaleSize = {f->to_wide, f->to_high};
    d.enableSharpening = f->sharp >= 0, d.sharpness = f->sharp >= 0 ? f->sharp : 0, d.frameTimeDelta = f->ms, d.preExposure = f->exposure, d.reset = f->reset;
    d.cameraNear = f->near, d.cameraFar = f->far, d.cameraFovAngleVertical = f->angle, d.viewSpaceToMetersFactor = 1;
    if ((e = ffxFsr3UpscalerContextDispatch(&now->context, &d))) {
        fprintf(stderr, "[upscale] FSR 3: a frame failed, 0x%x\n", (unsigned)e);
        return 0;
    }
    return 1;
}
