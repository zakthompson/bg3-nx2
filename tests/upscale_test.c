// The game's seven steps of FSR 2 as they come, with made-up images: which still run, what the other upscaler gets, and what happens without it
#define BG3_ASR
#include "../runtime/src/upscale.c"
#include <assert.h>
volatile uint64_t bg3_world_frames, bg3_played_from;
static int g_off_now, g_works = 1, g_ran, g_through;
static Bg3Frame g_got;
int bg3_ab_off(const char *name) { return !strcmp(name, "upscale") && g_off_now; }
void bg3_vulkan_by_name(VkInstance i, PFN_vkGetInstanceProcAddr of) { (void)i, (void)of; }
int bg3_asr_run(const Bg3Frame *f, VkPhysicalDevice p, VkDevice d, PFN_vkGetDeviceProcAddr of) { (void)p, (void)d, (void)of; return g_got = *f, g_ran++, g_works; }
static VKAPI_ATTR void VKAPI_CALL through(VkCommandBuffer cb, uint32_t x, uint32_t y, uint32_t z) { (void)cb, (void)x, (void)y, (void)z; g_through |= 1 << t.step; }
static int g_barriers;
static VKAPI_ATTR void VKAPI_CALL ready(VkCommandBuffer cb, VkPipelineStageFlags a, VkPipelineStageFlags b, VkDependencyFlags d, uint32_t n1, const VkMemoryBarrier *m, uint32_t n2,
                                        const VkBufferMemoryBarrier *bu, uint32_t n, const VkImageMemoryBarrier *im) {
    (void)cb, (void)a, (void)b, (void)d, (void)n1, (void)m, (void)n2, (void)bu;
    assert(n == 1 && im->image == (VkImage)(uintptr_t)107), g_barriers += im->newLayout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL ? 1 : 100;
}
static struct { Constants c; float sharp[4]; } g_memory;
static void bound(uint64_t set, int slot, uint64_t im, VkFormat format, uint32_t wide, uint32_t high) { // its view has the number + 1000
    put(IMAGE, im, (Entry){.c = (uint32_t)format, .d = wide, .e = high}), put(VIEW, im + 1000, (Entry){.a = im});
    pthread_mutex_lock(&g_lock), set_of(set, 1)->slot[slot] = (Slot){.there = 1, .what = im + 1000}, pthread_mutex_unlock(&g_lock);
}
static void bound_too(uint64_t set, int slot, uint64_t im) { pthread_mutex_lock(&g_lock), set_of(set, 0)->slot[slot] = (Slot){.there = 1, .what = im + 1000}, pthread_mutex_unlock(&g_lock); }
static int frame(void) { // which steps of the game's ran, a bit each
    static const char *order[STEPS] = {"reactive", "luminance pyramid", "depth before", "depth clip", "lock", "accumulate", "sharpen"}; // as the game has them
    g_through = g_ran = g_barriers = 0;
    for (int i = 0; i < STEPS; i++) {
        t.cb = (VkCommandBuffer)(uintptr_t)8, t.step = 0, t.set[1] = 0, t.offsets_n = 0;
        for (int k = 0; k < STEPS; k++) if (!strcmp(g_step[k].name, order[i])) t.step = k + 1;
        assert(t.step == i + 1); // the rest of upscale.c counts them in this order
        if (i == 2) t.set[1] = 51;
        if (i == 3) t.set[1] = 52;
        if (i == 6) t.set[1] = 53, t.offsets_n = 2, t.offsets[0] = offsetof(__typeof__(g_memory), c), t.offsets[1] = offsetof(__typeof__(g_memory), sharp);
        dispatch(t.cb, 1, 1, 1);
    }
    t.cb = NULL;
    return g_through;
}
enum { ALL = 0xfe, MASKS = 1 << 1 };
int main(void) {
    setenv("BG3_UPSCALE", "asr", 1);
    g_dispatch = through, g_barrier = ready;
    assert(bg3_upscale_wanted());
    bound(51, 5, 105, VK_FORMAT_B10G11R11_UFLOAT_PACK32, 853, 480), bound(51, 6, 106, VK_FORMAT_R16G16_SFLOAT, 853, 480), bound(51, 7, 107, VK_FORMAT_D32_SFLOAT_S8_UINT, 853, 480);
    bound(52, 6, 108, VK_FORMAT_R8_UNORM, 853, 480), bound(52, 7, 109, VK_FORMAT_R8_UNORM, 853, 480);
    bound(53, 2, 110, VK_FORMAT_B10G11R11_UFLOAT_PACK32, 1280, 720);
    put(MEMORY, 70, (Entry){.a = (uint64_t)(uintptr_t)&g_memory}), put(BUFFER, 71, (Entry){.a = 70});
    bound_too(53, 0, 71 - 1000), bound_too(53, 1, 71 - 1000);
    g_memory.c = (Constants){.size = {853, 480}, .to = {1280, 720}, .frame = 9, .depth = {-0.00006667f, 0.1f, 0, 0.445f}, .jitter = {0.25f, -0.125f}, .motion = {-1 / 853.f, -1 / 480.f}, .exposure = 1, .seconds = 0.033f};
    g_memory.sharp[0] = 1;

    assert(frame() == MASKS && g_ran == 1 && g_barriers == 101); // the masks are made afresh, nothing else of the game's runs, and the depth is put back
    assert(g_got.colour.image == (VkImage)(uintptr_t)105 && g_got.motion.image == (VkImage)(uintptr_t)106 && g_got.depth.image == (VkImage)(uintptr_t)107);
    assert(g_got.reactive.image == (VkImage)(uintptr_t)108 && g_got.composition.image == (VkImage)(uintptr_t)109 && g_got.output.image == (VkImage)(uintptr_t)110);
    assert(g_got.wide == 853 && g_got.high == 480 && g_got.to_wide == 1280 && g_got.to_high == 720 && g_got.jitter[0] == 0.25f && g_got.jitter[1] == -0.125f);
    assert(fabsf(g_got.motion_scale[0] + 1) < 1e-5f && fabsf(g_got.motion_scale[1] + 1) < 1e-5f && fabsf(g_got.near - 0.1f) < 1e-4f && fabsf(g_got.far - 1500) < 2);
    assert(fabsf(g_got.ms - 33) < 0.01f && g_got.sharp == 1 && !g_got.reset);

    g_off_now = 1, assert(frame() == ALL && !g_ran); // the game's own, whole
    g_off_now = 0, assert(frame() == MASKS && g_ran == 1 && g_got.reset); // what is remembered is from before
    assert(frame() == MASKS && !g_got.reset);
    g_memory.c.frame = 0, assert(frame() == MASKS && g_got.reset), g_memory.c.frame = 9;

    g_works = 0, assert(frame() == MASKS && g_ran == 1); // it fails: from the next on the game's
    g_works = 1, assert(frame() == ALL && !g_ran);
    puts("upscale_test: ok");
    return 0;
}
