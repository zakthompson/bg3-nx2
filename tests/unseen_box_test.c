// The pipelines for the boxes of unseen.c, with a Vulkan that only checks: the game may destroy a render pass before a box was ever drawn in it, and the
// handle may come again. In the last battle a pipeline was made with a render pass that was gone, and the game crashed.
#undef NDEBUG
#include "../runtime/src/unseen_box.c"
#include <assert.h>

enum { PASS = 0x100, OTHER = 0x101, PASSES = 2 };
static int g_alive[PASSES], g_made, g_life_of[PASSES];
static uint8_t g_memory[SLOTS * BOXES * sizeof(PlacedBox)];
static uint64_t g_bound[8];
static int g_binds;
static VkResult create(VkDevice d, VkPipelineCache c, uint32_t n, const VkGraphicsPipelineCreateInfo *in, const VkAllocationCallbacks *a, VkPipeline *out) {
    (void)d, (void)c, (void)a;
    const uint64_t pass = (uint64_t)in->renderPass;
    assert(n == 1 && pass >= PASS && pass < PASS + PASSES && g_alive[pass - PASS]); // the render pass has to be there
    *out = (VkPipeline)(uint64_t)(0x9000 + 0x100 * (pass - PASS) + (uint64_t)g_life_of[pass - PASS]);
    return g_made++, VK_SUCCESS;
}
static VkResult create_layout(VkDevice d, const VkPipelineLayoutCreateInfo *in, const VkAllocationCallbacks *a, VkPipelineLayout *out) { (void)d, (void)in, (void)a, *out = (VkPipelineLayout)0x70ull; return VK_SUCCESS; }
static void bind(VkCommandBuffer cb, VkPipelineBindPoint p, VkPipeline which) { (void)cb, (void)p, g_bound[g_binds++ % 8] = (uint64_t)which; }
static void vertices(VkCommandBuffer cb, uint32_t f, uint32_t n, const VkBuffer *b, const VkDeviceSize *o) { (void)cb, (void)f, (void)n, (void)b, (void)o; }
static void draws(VkCommandBuffer cb, uint32_t v, uint32_t n, uint32_t f, uint32_t i) { (void)cb, (void)v, (void)n, (void)f, (void)i; }
static void begin(VkCommandBuffer cb, VkQueryPool p, uint32_t q, VkQueryControlFlags f) { (void)cb, (void)p, (void)q, (void)f; }
static void end(VkCommandBuffer cb, VkQueryPool p, uint32_t q) { (void)cb, (void)p, (void)q; }

static const VkPipelineLayout LAYOUT = (VkPipelineLayout)0x50ull;
static void game_makes(uint64_t pipeline, uint64_t pass) { // one that draws the picture into the finished depth
    const VkPipelineColorBlendStateCreateInfo blend = {.attachmentCount = 4};
    const VkDynamicState states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    const VkPipelineDynamicStateCreateInfo dynamic = {.dynamicStateCount = 2, .pDynamicStates = states};
    const VkGraphicsPipelineCreateInfo in = {.pColorBlendState = &blend, .pDynamicState = &dynamic, .layout = LAYOUT, .renderPass = (VkRenderPass)pass};
    bg3_box_pipeline((VkPipeline)pipeline, &in, 0, 1);
}
static uint64_t box_with(uint64_t pipeline) { // which pipeline of ours draws it; 0: none
    static const PlacedBox box;
    const uint32_t one = 1;
    g_binds = 0;
    if (!bg3_box_draw(NULL, (VkPipeline)pipeline, VK_NULL_HANDLE, 0, VK_NULL_HANDLE, 0, 1, &one, &box, 0)) return 0;
    assert(g_binds == 2 && g_bound[1] == pipeline); // the game's is bound again
    return g_bound[0];
}
static void appears(uint64_t pass) { g_alive[pass - PASS] = 1, g_life_of[pass - PASS]++; }
static void goes(uint64_t pass) { bg3_box_pass_gone((VkRenderPass)pass), g_alive[pass - PASS] = 0; } // as the hook does: first we are told, then it is destroyed

int main(void) {
    g_create = create, g_create_layout = create_layout, g_bind = bind, g_vertices = vertices, g_draw = draws, g_begin = begin, g_end = end;
    g_start = g_memory, g_compare = VK_COMPARE_OP_GREATER_OR_EQUAL;
    const VkDescriptorSetLayoutBinding camera = {.binding = 2, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_VERTEX_BIT};
    const VkDescriptorSetLayoutCreateInfo set = {.bindingCount = 1, .pBindings = &camera};
    const VkDescriptorSetLayout first = (VkDescriptorSetLayout)0x40ull;
    const VkPipelineLayoutCreateInfo layout = {.setLayoutCount = 1, .pSetLayouts = &first};
    bg3_box_set_layout(first, &set), bg3_box_layout(LAYOUT, &layout);

    // Ours is only made when it is needed, once for all that are alike
    appears(PASS), game_makes(1, PASS), game_makes(2, PASS);
    assert(!g_made && box_with(1) == 0x9001 && box_with(2) == 0x9001 && g_made == 1);

    // The render pass goes before a box was drawn in it: the game's pipeline is still good, and so is ours
    appears(OTHER), game_makes(3, OTHER), goes(OTHER);
    assert(box_with(3) == 0x9101);

    // The same handle again is another render pass, for which the one made for the first doesn't count
    appears(OTHER), game_makes(4, OTHER);
    assert(box_with(4) == 0x9102 && box_with(3) == 0x9101);

    // Gone after it was needed: nothing more is made
    const int made = g_made;
    goes(PASS), goes(OTHER);
    assert(g_made == made && box_with(1) == 0x9001 && box_with(4) == 0x9102);
    printf("unseen_box_test: ok: no pipeline with a render pass that is gone\n");
}
