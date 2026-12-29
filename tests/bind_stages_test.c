// Sets are bound for the stages that pipelines have; compute, and everything before the first pipeline, goes the usual way.
#include "../runtime/src/bind_stages.c"
#include <assert.h>
static int g_ab, g_one, g_two;
static VkBindDescriptorSetsInfo g_last;
int bg3_ab_off(const char *name) { return !strcmp(name, "stages") && g_ab; }
static VKAPI_ATTR void VKAPI_CALL one(VkCommandBuffer cb, VkPipelineBindPoint point, VkPipelineLayout l, uint32_t first, uint32_t n, const VkDescriptorSet *s, uint32_t on, const uint32_t *o) {
    (void)cb, (void)point, (void)l, (void)first, (void)n, (void)s, (void)on, (void)o, g_one++;
}
static VKAPI_ATTR void VKAPI_CALL two(VkCommandBuffer cb, const VkBindDescriptorSetsInfo *in) { (void)cb, g_last = *in, g_two++; }
static int g_there;
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL get(VkDevice dev, const char *name) { (void)dev; return g_there && !strcmp(name, "vkCmdBindDescriptorSets2KHR") ? (PFN_vkVoidFunction)two : NULL; }
int main(void) {
    const char *const name = "vkCmdBindDescriptorSets";
    setenv("BG3_BIND_STAGES", "2", 1);
    assert(bg3_bind_stages_function("vkCmdDraw", (PFN_vkVoidFunction)one) == (PFN_vkVoidFunction)one && !bg3_bind_stages_function(name, NULL));
    PFN_vkCmdBindDescriptorSets f = (PFN_vkCmdBindDescriptorSets)bg3_bind_stages_function(name, (PFN_vkVoidFunction)one);
    assert(f != one);
    const VkDescriptorSet sets[3] = {(VkDescriptorSet)(uintptr_t)16, (VkDescriptorSet)(uintptr_t)32, (VkDescriptorSet)(uintptr_t)48};
    const VkPipelineLayout layout = (VkPipelineLayout)(uintptr_t)64;
    uint32_t offsets[2] = {256, 512};
    const VkCommandBuffer cb = (VkCommandBuffer)(uintptr_t)80;
    f(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 2, sets, 2, offsets);
    assert(g_one == 1 && !g_two); // no pipeline yet
    const VkPipelineShaderStageCreateInfo s[3] = {{.stage = VK_SHADER_STAGE_VERTEX_BIT}, {.stage = VK_SHADER_STAGE_FRAGMENT_BIT}, {.stage = VK_SHADER_STAGE_GEOMETRY_BIT}};
    const VkGraphicsPipelineCreateInfo p[2] = {{.stageCount = 1, .pStages = s}, {.stageCount = 2, .pStages = s}};
    bg3_bind_stages_pipelines(2, p);
    bg3_bind_stages_device(NULL, get, NULL, NULL); // the driver doesn't have it
    f(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 2, sets, 2, offsets);
    assert(g_one == 2 && !g_two);
    g_one = 1, g_there = 1, bg3_bind_stages_device(NULL, get, NULL, NULL);
    f(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 2, sets, 2, offsets);
    assert(g_one == 1 && g_two == 1 && g_last.stageFlags == (VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT) && g_last.layout == layout && g_last.firstSet == 1 && g_last.descriptorSetCount == 2 &&
           g_last.pDescriptorSets == sets && g_last.dynamicOffsetCount == 2 && g_last.pDynamicOffsets == offsets && g_last.sType == VK_STRUCTURE_TYPE_BIND_DESCRIPTOR_SETS_INFO && !g_last.pNext);
    f(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, sets, 0, NULL);
    assert(g_one == 2 && g_two == 1);
    const VkGraphicsPipelineCreateInfo q = {.stageCount = 3, .pStages = s};
    bg3_bind_stages_pipelines(1, &q);
    f(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 3, sets, 0, NULL);
    assert(g_two == 2 && g_last.stageFlags & VK_SHADER_STAGE_GEOMETRY_BIT);
    g_ab = 1, bg3_bind_stages_frame();
    f(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 3, sets, 0, NULL);
    assert(g_one == 3 && g_two == 2);
    g_ab = 0, bg3_bind_stages_frame();
    // What is counted: the same again; another offset; one of three changed
    __atomic_store_n(&g_same, 0, __ATOMIC_RELAXED), __atomic_store_n(&g_first_same, 0, __ATOMIC_RELAXED);
    f(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 3, sets, 0, NULL);
    assert(g_same == 3 && g_first_same == 3);
    f(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, sets + 2, 2, offsets), offsets[1] = 768, f(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, sets + 2, 2, offsets);
    assert(g_same == 3);
    f(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, sets + 2, 2, offsets);
    assert(g_same == 4);
    const VkDescriptorSet other[3] = {sets[0], sets[2], sets[2]};
    f(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 3, other, 2, offsets);
    assert(g_same == 6 && g_first_same == 5);
    puts("ok");
    return 0;
}
