// Which pipelines of the pass with what can be seen through are smoke and fire, and that the log adds up.
#include "../runtime/src/vk_effects.c"
#include <assert.h>

static const EffectPipe *made(uint64_t handle, int blends, int writes, uint32_t vertex, uint32_t instance) {
    const VkPipelineColorBlendAttachmentState b[2] = {{.blendEnable = (VkBool32)blends, .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA, .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA}};
    const VkPipelineColorBlendStateCreateInfo c = {.attachmentCount = 2, .pAttachments = b};
    const VkPipelineDepthStencilStateCreateInfo d = {.depthTestEnable = 1, .depthWriteEnable = (VkBool32)writes};
    const VkVertexInputBindingDescription v[3] = {{0, 20, VK_VERTEX_INPUT_RATE_VERTEX}, {1, vertex - 20, VK_VERTEX_INPUT_RATE_VERTEX}, {2, instance, VK_VERTEX_INPUT_RATE_INSTANCE}};
    const VkPipelineVertexInputStateCreateInfo i = {.vertexBindingDescriptionCount = instance ? 3 : 2, .pVertexBindingDescriptions = v};
    bg3_effects_pipeline((VkPipeline)(uintptr_t)handle, &(VkGraphicsPipelineCreateInfo){.pColorBlendState = &c, .pDepthStencilState = &d, .pVertexInputState = &i});
    return bg3_effects_about((VkPipeline)(uintptr_t)handle);
}
int main(void) {
    setenv("BG3_EFFECTS_LOG", "2", 1);
    const EffectPipe *fire = made(0x1000, 1, 0, 52, 64), *hair = made(0x2000, 1, 0, 28, 0), *glass = made(0x3000, 1, 0, 28, 80);
    assert(fire && fire->n == 1 && fire->vertex == 52 && fire->instanced == 64 && fire->from == VK_BLEND_FACTOR_SRC_ALPHA && fire->tests_depth);
    assert(bg3_effects_soft(fire) && !bg3_effects_soft(hair) && !bg3_effects_soft(glass) && !bg3_effects_soft(NULL));
    assert(!bg3_effects_soft(made(0x4000, 0, 0, 52, 64)) && !bg3_effects_soft(made(0x5000, 1, 1, 52, 64)));
    assert(!bg3_effects_about((VkPipeline)(uintptr_t)0x6000));
    assert(made(0x1000, 1, 0, 28, 0) == fire && !bg3_effects_soft(fire) && fire->n == 1); // the handle comes again
    for (uint64_t i = 1; i < 6000; i++) assert(made(0x100000 + i * 64, 1, 0, 36, 64)); // the game makes a few thousand
    assert(bg3_effects_about((VkPipeline)(uintptr_t)0x2000) == hair && hair->vertex == 28);
    const EffectState s = {.pipe = hair, .width = 853, .in = 1};
    assert(bg3_effects_begin(NULL, &s, 300, 2) == -1 && !g_draws);
    for (int i = 0; i < LATER; i++) bg3_effects_frame();
    assert(g_now && bg3_effects_begin(NULL, &s, 300, 2) == -1 && g_draws == 1 && g_draw[0].pipe == hair);
    bg3_effects_end(NULL, -1);
    for (int i = 0; i <= LATER; i++) bg3_effects_frame();
    assert(!g_now && !g_draws);
    puts("ok");
}
