// Arm's Accuracy Super Resolution (MIT, github.com/arm/accuracy-super-resolution-generic-library) for upscale.c: FSR 2 with its large steps
// drawn instead of computed and with 16 bits. Built by tools/build_upscalers.sh if the library is there.
//
//   BG3_ASR=1 to 4   Arm's own settings: quality, balanced, performance (3, unless set), ultra performance
#include "upscale.h"
#include "upscale_vk.h"
#include <cstdio>
#include <cstdlib>
#include "host/ffxm_fsr2.h"
#include "host/backends/vk/ffxm_vk.h"
using namespace arm;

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
        bg3_upscale_of_device(of), device.vkDevice = dev, device.vkPhysicalDevice = phys, device.vkDeviceProcAddr = bg3_upscale_device_function;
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
    bg3_upscale_depth(f->depth.image, f->depth.format);
    if (!now) {
        const char *q = getenv("BG3_ASR");
        const int quality = q && atoi(q) >= 1 && atoi(q) <= 4 ? atoi(q) : 3;
        static const char *const name[4] = {"quality", "balanced", "performance", "ultra performance"};
        FfxmFsr2ContextDescription d = {};
        to[0] = f->to_wide, to[1] = f->to_high;
        most[0] = f->to_wide < 1280 ? f->to_wide : 1280, most[1] = f->to_high < 720 ? f->to_high : 720; // the largest size that render_size.c has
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
    // It takes the game's exposure out of the picture and puts in one of its own, from a mean brightness that follows within a second. After a jump of
    // the game's exposure (another scene) that is so far off that nothing is left of the picture in 8 and 16 bits: black, and then it fades in again.
    // So it gets the exposure compared with one that is near, and starts anew when that has to change.
    static float near;
    const int jump = !(near > 0) || f->exposure > near * 4 || f->exposure < near / 4;
    if (jump || f->reset) near = f->exposure > 0 ? f->exposure : 1;
    FfxmFsr2DispatchDescription d = {};
    d.commandList = ffxmGetCommandListVK(f->cb);
    d.color = resource(f->colour, 0, 0), d.depth = resource(f->depth, 1, 0), d.motionVectors = resource(f->motion, 0, 0), d.output = resource(f->output, 0, 1);
    if (f->reactive.image) d.reactive = resource(f->reactive, 0, 0);
    if (f->composition.image) d.transparencyAndComposition = resource(f->composition, 0, 0);
    d.jitterOffset = {f->jitter[0], f->jitter[1]}, d.motionVectorScale = {f->motion_scale[0], f->motion_scale[1]}, d.renderSize = {f->wide, f->high};
    d.enableSharpening = f->sharp >= 0, d.sharpness = f->sharp, d.frameTimeDelta = f->ms, d.preExposure = f->exposure > 0 ? f->exposure / near : 1, d.reset = f->reset || jump;
    d.cameraNear = f->near, d.cameraFar = f->far, d.cameraFovAngleVertical = f->angle, d.viewSpaceToMetersFactor = 1;
    if ((e = ffxmFsr2ContextDispatch(now, &d))) { fprintf(stderr, "[upscale] ASR: a frame failed, 0x%x\n", e); return 0; }
    return 1;
}
