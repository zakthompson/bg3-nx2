// vkCmdBindDescriptorSets binds for every stage of drawing there is. The driver (nvk_cmd_dirty_cbufs_for_descriptors) then goes through 16 constant buffers
// for each of five groups of stages, though the game's pipelines have vertices and pixels only; 4 to 6% of the time of the longest recording job
// in Act 3 (log 408). vkCmdBindDescriptorSets2 (Vulkan 1.4) names the stages.
//
//   BG3_BIND_STAGES=1  binds only for the stages that any pipeline has had so far. With BG3_AB=stages:<seconds> in turns with the game's way.
//                  =2  also counts how many sets are bound anew although they are bound already, with the same offsets.
//
// A pipeline with a new stage may come while others are recording. What they have bound isn't there for that stage, so the game can't use it in the same
// command buffer without binding again; the driver makes pipelines in more time than a frame, and this can only happen once for each stage.
#include "bind_stages.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static PFN_vkCmdBindDescriptorSets g_bind;
static PFN_vkCmdBindDescriptorSets2 g_bind2;
static VkShaderStageFlags g_stages; // that any pipeline had
static int g_on, g_off;
static uint64_t g_calls, g_sets, g_same, g_first_same; // counted: calls, sets in them, sets bound already, and those of them that come first in their call
static int asked(void) {
    static int is = -1;
    if (is < 0) { const char *e = getenv("BG3_BIND_STAGES"); is = e ? atoi(e) : 0; }
    return is;
}
void bg3_bind_stages_pipelines(uint32_t n, const VkGraphicsPipelineCreateInfo *info) {
    if (!asked()) return;
    VkShaderStageFlags all = 0;
    for (uint32_t i = 0; info && i < n; i++) for (uint32_t k = 0; k < info[i].stageCount; k++) all |= info[i].pStages[k].stage;
    const VkShaderStageFlags before = __atomic_fetch_or(&g_stages, all, __ATOMIC_ACQ_REL);
    if (all & ~before) fprintf(stderr, "[stages] sets are bound for stages 0x%x\n", before | all);
}
static void count(VkCommandBuffer cb, uint32_t first, uint32_t n, const VkDescriptorSet *sets, uint32_t offsets_n, const uint32_t *offsets) {
    static _Thread_local struct { VkCommandBuffer cb; VkDescriptorSet set[8]; uint32_t offsets[8], of[8][8]; } t;
    if (t.cb != cb) memset(&t, 0, sizeof t), t.cb = cb;
    uint32_t same = 0, before = 0;
    // Which offset belongs to which set isn't known here; with several sets that have any, all count as changed unless all are as before
    for (uint32_t i = 0; i < n && first + i < 8; i++) {
        const uint32_t k = first + i, mine = n == 1 ? offsets_n : i + 1 == n ? offsets_n : 0;
        const int is = t.set[k] == sets[i] && t.offsets[k] == mine && mine <= 8 && (!mine || !memcmp(t.of[k], offsets, mine * 4));
        same += (uint32_t)is, before += is && same == i + 1;
        t.set[k] = sets[i], t.offsets[k] = mine;
        if (mine && mine <= 8) memcpy(t.of[k], offsets, mine * 4);
    }
    __atomic_fetch_add(&g_calls, 1, __ATOMIC_RELAXED), __atomic_fetch_add(&g_sets, n, __ATOMIC_RELAXED), __atomic_fetch_add(&g_same, same, __ATOMIC_RELAXED), __atomic_fetch_add(&g_first_same, before, __ATOMIC_RELAXED);
}
static VKAPI_ATTR void VKAPI_CALL bind(VkCommandBuffer cb, VkPipelineBindPoint point, VkPipelineLayout layout, uint32_t first, uint32_t n, const VkDescriptorSet *sets, uint32_t offsets_n, const uint32_t *offsets) {
    const VkShaderStageFlags stages = __atomic_load_n(&g_stages, __ATOMIC_RELAXED);
    if (point != VK_PIPELINE_BIND_POINT_GRAPHICS || !stages || !g_bind2) {
        g_bind(cb, point, layout, first, n, sets, offsets_n, offsets);
        return;
    }
    if (g_on == 2) count(cb, first, n, sets, offsets_n, offsets);
    if (__atomic_load_n(&g_off, __ATOMIC_RELAXED)) {
        g_bind(cb, point, layout, first, n, sets, offsets_n, offsets);
        return;
    }
    const VkBindDescriptorSetsInfo to = {.sType = VK_STRUCTURE_TYPE_BIND_DESCRIPTOR_SETS_INFO, .stageFlags = stages, .layout = layout, .firstSet = first, .descriptorSetCount = n, .pDescriptorSets = sets,
                                         .dynamicOffsetCount = offsets_n, .pDynamicOffsets = offsets};
    g_bind2(cb, &to);
}
PFN_vkVoidFunction bg3_bind_stages_function(const char *name, PFN_vkVoidFunction f) {
    if (!f || !name || strcmp(name, "vkCmdBindDescriptorSets") || !asked()) return f;
    g_bind = (PFN_vkCmdBindDescriptorSets)f, g_on = asked();
    return (PFN_vkVoidFunction)bind;
}
void bg3_bind_stages_device(PFN_vkGetInstanceProcAddr of_instance, PFN_vkGetDeviceProcAddr of_device, VkInstance instance, VkDevice dev) {
    if (!asked()) return;
    static const char *const name[2] = {"vkCmdBindDescriptorSets2", "vkCmdBindDescriptorSets2KHR"};
    PFN_vkVoidFunction two = NULL;
    for (int i = 0; i < 2 && !two; i++) two = of_device ? of_device(dev, name[i]) : NULL;
    for (int i = 0; i < 2 && !two; i++) two = of_instance ? of_instance(instance, name[i]) : NULL;
    fprintf(stderr, "[stages] %s\n", two ? "sets are bound only for the stages that are used" : "the driver can't bind sets for some stages only");
    __atomic_store_n(&g_bind2, (PFN_vkCmdBindDescriptorSets2)two, __ATOMIC_RELEASE);
}
void bg3_bind_stages_frame(void) {
    static uint32_t frames;
    if (!g_on) return;
    __atomic_store_n(&g_off, bg3_ab_off("stages"), __ATOMIC_RELAXED);
    if (g_on != 2 || ++frames % 300) return;
    double n[4]; uint64_t *of[4] = {&g_calls, &g_sets, &g_same, &g_first_same};
    for (int i = 0; i < 4; i++) n[i] = (double)__atomic_exchange_n(of[i], 0, __ATOMIC_RELAXED) / 300;
    fprintf(stderr, "[stages] per frame: %.0f calls with %.0f sets, %.0f of them bound already, %.0f at the beginning of their call\n", n[0], n[1], n[2], n[3]);
}
