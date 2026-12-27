// The boxes of unseen.c. They are drawn at the end of the G-buffer pass, when the depth of everything drawn is there, and change nothing: no color,
// no depth, only a query each. The pipeline's layout is compatible with that of the game's pipeline that was bound last in the first set, so the game's constants
// stay bound and the box is seen through the very same camera (set 0, binding 2, the third matrix, as in all the game's shaders of the depth pass).
#include "unseen_box.h"
#include "unseen_box_shader.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { GAME = 1 << 13, LAYOUTS = 1 << 15, KINDS = 128, STATES = 16, SLOTS = 5 };
typedef struct {
    uint64_t like; // what the first set and the push constants are
    VkPipelineLayout layout; // ours
    VkRenderPass pass;
    uint32_t subpass, colors, states, tried;
    VkSampleCountFlagBits samples;
    VkCompareOp compare; // NEVER: that of the depth pass
    VkBool32 clamp; // what is before or behind the map's range counts, too
    VkDynamicState state[STATES];
    int has_viewport;
    VkViewport viewport;
    VkRect2D scissor;
    VkPipeline ours;
} Kind; // of pipelines that ours has to be like
static Kind g_kind[KINDS];
static int g_kinds;
static struct { uint64_t pipeline; int kind; } g_game[GAME]; // the game's pipelines of the picture's pass
static VkCompareOp g_compare = VK_COMPARE_OP_NEVER; // of the pass before, which way depth goes
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static VkDevice g_dev;
static VkBuffer g_buffer;
static uint8_t *g_start;
static VkShaderModule g_shader;
static PFN_vkCreateGraphicsPipelines g_create;
static PFN_vkCreatePipelineLayout g_create_layout;
static PFN_vkCmdBindPipeline g_bind;
static PFN_vkCmdBindVertexBuffers g_vertices;
static PFN_vkCmdDraw g_draw;
static PFN_vkCmdBeginQuery g_begin;
static PFN_vkCmdEndQuery g_end;

// What the game's layouts are made of. If a handle comes again, the newer one counts.
enum { PUSHES = 4 };
typedef struct { uint64_t handle, is; VkDescriptorSetLayout first; uint32_t pushes; VkPushConstantRange push[PUSHES]; } Layout;
static Layout g_layout[LAYOUTS]; // of sets and of pipelines
static uint64_t mix(uint64_t h, uint64_t x) { return h = (h ^ x) * 0x9e3779b97f4a7c15ull, h ^ h >> 29; }
static Layout *layout_at(uint64_t handle, int room) { // with the lock
    for (uint32_t i = 0, at = (uint32_t)(mix(1, handle) >> 40); i < 64; i++) {
        Layout *l = g_layout + (at + i) % LAYOUTS;
        if (l->handle == handle || (room && !l->handle)) return l;
        if (!l->handle) return NULL;
    }
    return NULL;
}
static uint64_t chain(const void *next, uint64_t h) { // what follows: only the flags of the bindings are known here, anything else makes it one of its own
    static uint64_t odd;
    for (const VkBaseInStructure *n = next; n; n = n->pNext) {
        if (n->sType != VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO) { h = mix(h, __atomic_add_fetch(&odd, 1, __ATOMIC_RELAXED)); continue; }
        const VkDescriptorSetLayoutBindingFlagsCreateInfo *f = (const void *)n;
        for (uint32_t i = 0; i < f->bindingCount; i++) h = mix(h, (uint64_t)i << 32 | f->pBindingFlags[i]);
    }
    return h;
}
void bg3_box_set_layout(VkDescriptorSetLayout l, const VkDescriptorSetLayoutCreateInfo *in) {
    uint64_t h = chain(in->pNext, mix(in->flags, in->bindingCount));
    int constants = 0;
    for (uint32_t i = 0; i < in->bindingCount; i++) {
        const VkDescriptorSetLayoutBinding *b = in->pBindings + i;
        h = mix(mix(h, (uint64_t)b->binding << 32 | b->descriptorType), (uint64_t)b->descriptorCount << 32 | b->stageFlags);
        for (uint32_t k = 0; b->pImmutableSamplers && k < b->descriptorCount; k++) h = mix(h, (uint64_t)b->pImmutableSamplers[k]);
        constants |= b->binding == 2 && b->stageFlags & VK_SHADER_STAGE_VERTEX_BIT && (b->descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER || b->descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC);
    }
    pthread_mutex_lock(&g_lock);
    Layout *to = layout_at((uint64_t)l, 1);
    if (to) *to = (Layout){.handle = (uint64_t)l, .is = constants ? h | 1 : 0}; // 0: the camera isn't there
    pthread_mutex_unlock(&g_lock);
}
void bg3_box_layout(VkPipelineLayout l, const VkPipelineLayoutCreateInfo *in) {
    pthread_mutex_lock(&g_lock);
    const Layout *set = in->setLayoutCount ? layout_at((uint64_t)in->pSetLayouts[0], 0) : NULL;
    Layout new = {.handle = (uint64_t)l, .first = in->setLayoutCount ? in->pSetLayouts[0] : VK_NULL_HANDLE, .pushes = in->pushConstantRangeCount};
    uint64_t h = set && !in->pNext && !in->flags && new.pushes <= PUSHES ? set->is : 0;
    for (uint32_t i = 0; h && i < new.pushes; i++) {
        new.push[i] = in->pPushConstantRanges[i];
        h = mix(mix(h, new.push[i].stageFlags), (uint64_t)new.push[i].offset << 32 | new.push[i].size) | 1;
    }
    new.is = h;
    Layout *to = layout_at((uint64_t)l, 1);
    if (to) *to = new;
    pthread_mutex_unlock(&g_lock);
}
int bg3_box_ready(void) { return g_start && __atomic_load_n(&g_compare, __ATOMIC_RELAXED) != VK_COMPARE_OP_NEVER; }
static uint32_t place_of(uint64_t h) { return (uint32_t)((h ^ h >> 33) * 0xff51afd7ed558ccdull >> 40) % GAME; }
void bg3_box_pipeline(VkPipeline p, const VkGraphicsPipelineCreateInfo *in, int depth_only, int asks) {
    if (!g_start || !p) return;
    const VkPipelineDepthStencilStateCreateInfo *d = in->pDepthStencilState;
    if (depth_only && d && d->depthTestEnable && d->depthWriteEnable && d->depthCompareOp != VK_COMPARE_OP_ALWAYS && d->depthCompareOp != VK_COMPARE_OP_EQUAL)
        __atomic_store_n(&g_compare, d->depthCompareOp, __ATOMIC_RELAXED);
    if (!asks || (asks == 1 && !in->pColorBlendState)) return;
    if (asks == 2 && !(d && d->depthTestEnable && d->depthWriteEnable && d->depthCompareOp != VK_COMPARE_OP_ALWAYS && d->depthCompareOp != VK_COMPARE_OP_EQUAL)) return;
    Kind k = {.pass = in->renderPass, .subpass = in->subpass, .colors = asks == 1 ? in->pColorBlendState->attachmentCount : 0, .compare = asks == 1 ? VK_COMPARE_OP_NEVER : d->depthCompareOp,
              .clamp = asks == 2 && in->pRasterizationState && in->pRasterizationState->depthClampEnable,
              .samples = in->pMultisampleState ? in->pMultisampleState->rasterizationSamples : VK_SAMPLE_COUNT_1_BIT};
    int viewport = 0, scissor = 0, known = in->pNext == NULL && k.colors <= 8;
    for (uint32_t i = 0; in->pDynamicState && i < in->pDynamicState->dynamicStateCount; i++) {
        const VkDynamicState s = in->pDynamicState->pDynamicStates[i];
        if (s == VK_DYNAMIC_STATE_VIEWPORT || s == VK_DYNAMIC_STATE_SCISSOR || (s >= VK_DYNAMIC_STATE_LINE_WIDTH && s <= VK_DYNAMIC_STATE_STENCIL_REFERENCE)) {
            if (k.states < STATES) k.state[k.states++] = s;
            viewport |= s == VK_DYNAMIC_STATE_VIEWPORT, scissor |= s == VK_DYNAMIC_STATE_SCISSOR;
        } else known = 0; // one that ours would have to set and then bring back
    }
    const VkPipelineViewportStateCreateInfo *v = in->pViewportState;
    if (viewport != scissor || (!viewport && !(v && v->viewportCount == 1 && v->pViewports && v->pScissors))) known = 0;
    if (!viewport && known) k.has_viewport = 1, k.viewport = v->pViewports[0], k.scissor = v->pScissors[0];
    static int told;
    if (!known && !__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED)) {
        fprintf(stderr, "[unseen] a pipeline that ours can't be like: more about it %d, colors %u, viewport %d, scissor %d, dynamic", in->pNext ? (int)((const VkBaseInStructure *)in->pNext)->sType : 0, k.colors, viewport, scissor);
        for (uint32_t i = 0; in->pDynamicState && i < in->pDynamicState->dynamicStateCount; i++) fprintf(stderr, " %d", (int)in->pDynamicState->pDynamicStates[i]);
        fprintf(stderr, "\n");
    }
    pthread_mutex_lock(&g_lock);
    const Layout *l = layout_at((uint64_t)in->layout, 0);
    static int without;
    if (!l || !l->is) {
        if (known && !without++) fprintf(stderr, "[unseen] a pipeline whose layout %s\n", l ? "hasn't the camera in its first set" : "isn't known");
        known = 0;
    } else k.like = l->is;
    int kind = -1;
    for (int i = 0; known && i < g_kinds && kind < 0; i++) {
        const Kind *o = g_kind + i;
        if (o->like == k.like && o->pass == k.pass && o->subpass == k.subpass && o->colors == k.colors && o->samples == k.samples && o->compare == k.compare && o->clamp == k.clamp && o->states == k.states &&
            !memcmp(o->state, k.state, sizeof k.state) && o->has_viewport == k.has_viewport && !memcmp(&o->viewport, &k.viewport, sizeof k.viewport) &&
            !memcmp(&o->scissor, &k.scissor, sizeof k.scissor)) kind = i;
    }
    if (known && kind < 0 && g_kinds < KINDS) {
        const VkPipelineLayoutCreateInfo ours = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &l->first, .pushConstantRangeCount = l->pushes, .pPushConstantRanges = l->push};
        if (!g_create_layout(g_dev, &ours, NULL, &k.layout)) g_kind[kind = g_kinds++] = k; // now, as the game may destroy its own
        if (kind == KINDS - 1) fprintf(stderr, "[unseen] no more kinds of pipelines\n");
    }
    for (uint32_t i = 0, at = place_of((uint64_t)p); i < 64; i++) { // a handle can come again with another pipeline
        const uint32_t e = (at + i) % GAME;
        if (g_game[e].pipeline && g_game[e].pipeline != (uint64_t)p) continue;
        g_game[e].pipeline = (uint64_t)p, g_game[e].kind = kind;
        break;
    }
    pthread_mutex_unlock(&g_lock);
}
static void make(Kind *k) { // with the lock
    k->tried = 1;
    const VkPipelineShaderStageCreateInfo stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = g_shader, .pName = "main"};
    const VkVertexInputBindingDescription binding = {0, sizeof(PlacedBox), VK_VERTEX_INPUT_RATE_INSTANCE};
    const VkVertexInputAttributeDescription attribute[5] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12},
        {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 24}, {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 40}, {4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 56}};
    const VkPipelineVertexInputStateCreateInfo input = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &binding, .vertexAttributeDescriptionCount = 5, .pVertexAttributeDescriptions = attribute};
    const VkPipelineInputAssemblyStateCreateInfo assembly = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    const VkPipelineViewportStateCreateInfo viewport = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = k->has_viewport ? &k->viewport : NULL, .scissorCount = 1, .pScissors = k->has_viewport ? &k->scissor : NULL};
    const VkPipelineRasterizationStateCreateInfo raster = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .depthClampEnable = k->clamp, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1};
    const VkPipelineMultisampleStateCreateInfo samples = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = k->samples};
    const VkPipelineDepthStencilStateCreateInfo depth = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, .depthTestEnable = VK_TRUE, .depthCompareOp = k->compare != VK_COMPARE_OP_NEVER ? k->compare : __atomic_load_n(&g_compare, __ATOMIC_RELAXED)};
    const VkPipelineColorBlendAttachmentState nothing[8] = {{0}}; // no color is written
    const VkPipelineColorBlendStateCreateInfo blend = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = k->colors, .pAttachments = nothing};
    const VkPipelineDynamicStateCreateInfo dynamic = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = k->states, .pDynamicStates = k->state};
    const VkGraphicsPipelineCreateInfo info = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 1, .pStages = &stage, .pVertexInputState = &input, .pInputAssemblyState = &assembly, .pViewportState = &viewport,
                                               .pRasterizationState = &raster, .pMultisampleState = &samples, .pDepthStencilState = &depth, .pColorBlendState = &blend, .pDynamicState = k->states ? &dynamic : NULL,
                                               .layout = k->layout, .renderPass = k->pass, .subpass = k->subpass};
    const VkResult r = g_create(g_dev, VK_NULL_HANDLE, 1, &info, NULL, &k->ours);
    if (r) k->ours = VK_NULL_HANDLE;
    fprintf(stderr, "[unseen] pipeline %d for boxes, of %d kinds: %d, depth compared with %d\n", (int)(k - g_kind), g_kinds, (int)r, (int)depth.depthCompareOp);
}
// The game destroys a render pass (seen in the last battle, among them passes of kinds that had not been needed yet). Ours can only be made while that is still
// there, and the same handle can come again for another pass, which such a kind must not be taken for.
void bg3_box_pass_gone(VkRenderPass pass) {
    if (!g_start || !pass) return;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_kinds; i++) {
        if (g_kind[i].pass != pass) continue;
        if (!g_kind[i].tried) make(g_kind + i);
        g_kind[i].pass = VK_NULL_HANDLE;
    }
    pthread_mutex_unlock(&g_lock);
}
int bg3_box_draw(VkCommandBuffer cb, VkPipeline last, VkBuffer vertices, VkDeviceSize at, VkQueryPool pool, uint32_t first, uint32_t n, const uint32_t *count, const PlacedBox *box, uint32_t slot) {
    uint32_t all = 0;
    for (uint32_t i = 0; i < n; i++) all += count[i];
    if (!bg3_box_ready() || !last || !all || all > BOXES) return 0;
    VkPipeline ours = VK_NULL_HANDLE;
    pthread_mutex_lock(&g_lock);
    for (uint32_t i = 0, p = place_of((uint64_t)last); i < 64 && g_game[(p + i) % GAME].pipeline; i++) {
        if (g_game[(p + i) % GAME].pipeline != (uint64_t)last) continue;
        Kind *k = g_game[(p + i) % GAME].kind >= 0 ? g_kind + g_game[(p + i) % GAME].kind : NULL;
        if (k && !k->tried) make(k);
        if (k) ours = k->ours;
        break;
    }
    pthread_mutex_unlock(&g_lock);
    if (!ours) {
        static int told;
        if (!__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED)) fprintf(stderr, "[unseen] no boxes with pipeline %llx; %d kinds\n", (unsigned long long)last, g_kinds);
        return 0;
    }
    static uint32_t used[SLOTS], used_in[SLOTS]; // several passes in one frame share its part of the buffer
    const uint32_t part = slot % SLOTS;
    pthread_mutex_lock(&g_lock);
    if (used_in[part] != slot) used_in[part] = slot, used[part] = 0;
    const uint32_t from = used[part];
    const int room = from + all <= BOXES;
    if (room) used[part] += all;
    pthread_mutex_unlock(&g_lock);
    if (!room) return 0;
    const VkDeviceSize start = ((VkDeviceSize)part * BOXES + from) * sizeof *box;
    memcpy(g_start + start, box, all * sizeof *box);
    g_bind(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ours);
    g_vertices(cb, 0, 1, &g_buffer, &start);
    for (uint32_t i = 0, at = 0; i < n; at += count[i++]) {
        g_begin(cb, pool, first + i, 0);
        g_draw(cb, 36, count[i], 0, at);
        g_end(cb, pool, first + i);
    }
    g_bind(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, last);
    if (vertices) g_vertices(cb, 0, 1, &vertices, &at);
    return 1;
}
void bg3_box_device(PFN_vkGetInstanceProcAddr gipa, PFN_vkGetDeviceProcAddr gdpa, VkInstance instance, VkPhysicalDevice gpu, VkDevice dev) {
    if (g_start) return;
    g_dev = dev;
#define GET(type, name) PFN_##name type = (PFN_##name)gdpa(dev, #name)
    GET(create_buffer, vkCreateBuffer); GET(needs, vkGetBufferMemoryRequirements); GET(allocate, vkAllocateMemory);
    GET(bind, vkBindBufferMemory); GET(map, vkMapMemory); GET(shader, vkCreateShaderModule);
#undef GET
    g_create_layout = (PFN_vkCreatePipelineLayout)gdpa(dev, "vkCreatePipelineLayout");
    g_create = (PFN_vkCreateGraphicsPipelines)gdpa(dev, "vkCreateGraphicsPipelines"), g_bind = (PFN_vkCmdBindPipeline)gdpa(dev, "vkCmdBindPipeline");
    g_vertices = (PFN_vkCmdBindVertexBuffers)gdpa(dev, "vkCmdBindVertexBuffers"), g_draw = (PFN_vkCmdDraw)gdpa(dev, "vkCmdDraw");
    g_begin = (PFN_vkCmdBeginQuery)gdpa(dev, "vkCmdBeginQuery"), g_end = (PFN_vkCmdEndQuery)gdpa(dev, "vkCmdEndQuery");
    PFN_vkGetPhysicalDeviceMemoryProperties types = (PFN_vkGetPhysicalDeviceMemoryProperties)gipa(instance, "vkGetPhysicalDeviceMemoryProperties");
    const VkBufferCreateInfo info = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = SLOTS * BOXES * sizeof(PlacedBox), .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    const VkShaderModuleCreateInfo code = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof BOX_SHADER, .pCode = BOX_SHADER};
    if (!types || !g_create || !g_create_layout || !g_bind || !g_vertices || !g_draw || create_buffer(dev, &info, NULL, &g_buffer) || shader(dev, &code, NULL, &g_shader)) return;
    VkPhysicalDeviceMemoryProperties t;
    VkMemoryRequirements need;
    types(gpu, &t), needs(dev, g_buffer, &need);
    const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    void *start = NULL;
    for (uint32_t i = 0; i < t.memoryTypeCount && !start; i++) {
        if (!(need.memoryTypeBits >> i & 1) || (t.memoryTypes[i].propertyFlags & want) != want) continue;
        const VkMemoryAllocateInfo a = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = need.size, .memoryTypeIndex = i};
        VkDeviceMemory m;
        if (allocate(dev, &a, NULL, &m)) continue;
        if (bind(dev, g_buffer, m, 0) || map(dev, m, 0, VK_WHOLE_SIZE, 0, &start)) return;
    }
    g_start = start;
}
