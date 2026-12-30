// The shader of the game isn't here, so only that nothing else is changed, that the pieces fit, and which pipeline is bound
#include "../runtime/src/vk_fsr.c"
#include <assert.h>
static int g_off_now, g_made;
int bg3_upscale_wanted(void) { return 0; }
int bg3_ab_off(const char *name) { return !strcmp(name, "fsr") && g_off_now; }
static VkResult shader(VkDevice d, const VkShaderModuleCreateInfo *in, const VkAllocationCallbacks *a, VkShaderModule *out) { (void)d, (void)in, (void)a; return *out = (VkShaderModule)(uintptr_t)(100 + g_made++), VK_SUCCESS; }
static VkResult pipeline(VkDevice d, VkPipelineCache c, uint32_t n, const VkComputePipelineCreateInfo *in, const VkAllocationCallbacks *a, VkPipeline *out) {
    (void)d, (void)c, (void)a;
    assert(n == 1 && in->stage.module == (VkShaderModule)(uintptr_t)100);
    return *out = (VkPipeline)(uintptr_t)900, VK_SUCCESS;
}
static uint32_t instructions(const uint32_t *w, uint32_t n) { // whole ones, up to the end
    uint32_t p = 0, k = 0;
    for (; p < n; p += w[p] >> 16, k++) assert(w[p] >> 16);
    assert(p == n);
    return k;
}
int main(void) {
    setenv("BG3_QUICK_FSR", "1", 1);
    static uint32_t w[FSR_WORDS], to[NEW];
    for (uint32_t i = 0; i < FSR_WORDS; i++) w[i] = i + 1000000;
    change(w, to);
    assert(to[0] == w[0] && to[3] == FSR_BOUND && to[4] == w[4] && to[FSR_CONSTANTS_AT - 1] == w[FSR_CONSTANTS_AT - 1] && !memcmp(to + FSR_CONSTANTS_AT, FSR_CONSTANTS, sizeof FSR_CONSTANTS));
    assert(to[NEW - 1] == w[FSR_WORDS - 1] && to[NEW - (FSR_WORDS - FSR_TO)] == w[FSR_TO] && to[NEW - (FSR_WORDS - FSR_TO) - 1] == FSR_READS[sizeof FSR_READS / 4 - 1]);
    assert(instructions(FSR_CONSTANTS, sizeof FSR_CONSTANTS / 4) == 6 && instructions(FSR_READS, sizeof FSR_READS / 4) > 100);
    uint32_t reads = 0;
    for (uint32_t p = 0; p < sizeof FSR_READS / 4; p += FSR_READS[p] >> 16) reads += (FSR_READS[p] & 0xffff) == 88, assert((FSR_READS[p] & 0xffff) != 95); // filtered; single points
    assert(reads == 5);
    // Another shader stays as it is
    const VkShaderModuleCreateInfo other = {.codeSize = sizeof w, .pCode = w};
    bg3_fsr_shader(shader, VK_NULL_HANDLE, &other, (VkShaderModule)(uintptr_t)7);
    assert(!g_shaders && !g_made);
    // As if it had been recognized
    g_shader[0].game = (VkShaderModule)(uintptr_t)7, g_shader[0].ours = (VkShaderModule)(uintptr_t)100, g_shaders = 1;
    VkComputePipelineCreateInfo in = {.stage = {.module = (VkShaderModule)(uintptr_t)7}};
    bg3_fsr_pipeline(pipeline, VK_NULL_HANDLE, VK_NULL_HANDLE, &in, (VkPipeline)(uintptr_t)50);
    assert(bg3_fsr_instead((VkPipeline)(uintptr_t)50) == (VkPipeline)(uintptr_t)900 && bg3_fsr_instead((VkPipeline)(uintptr_t)51) == (VkPipeline)(uintptr_t)51);
    g_off_now = 1;
    assert(bg3_fsr_instead((VkPipeline)(uintptr_t)50) == (VkPipeline)(uintptr_t)50);
    g_off_now = 0;
    // The handles come again for something else
    bg3_fsr_shader(shader, VK_NULL_HANDLE, &other, (VkShaderModule)(uintptr_t)7);
    bg3_fsr_pipeline(pipeline, VK_NULL_HANDLE, VK_NULL_HANDLE, &in, (VkPipeline)(uintptr_t)50);
    assert(bg3_fsr_instead((VkPipeline)(uintptr_t)50) == (VkPipeline)(uintptr_t)50);
    puts("fsr: ok");
    return 0;
}
