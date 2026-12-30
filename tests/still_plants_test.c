// Which pipelines draw the plants that are spread over the ground: the layouts of the motion pass as the game has them (the sacred pool in the Druid Grove).
#undef NDEBUG
#include "../runtime/src/vk_index.c"
#include <assert.h>

// What the rest of vk_index.c needs; nothing here calls it.
int bg3_ab_off(const char *name) { return (void)name, 0; }
int bg3_index_order(const void *in, void *out, uint32_t count, int bytes, uint32_t *before, uint32_t *after) { return (void)in, (void)out, (void)count, (void)bytes, (void)before, (void)after, 0; }
uint32_t bg3_index_runs(const uint32_t *index, uint32_t count, uint32_t vertices) { return (void)index, (void)count, (void)vertices, 0; }
int bg3_order_cache_get(OrderKey key, void *out, uint32_t room, uint32_t *size, uint32_t *before, uint32_t *after) { return (void)key, (void)out, (void)room, (void)size, (void)before, (void)after, 0; }
void bg3_order_cache_put(OrderKey key, const void *data, uint32_t size, uint32_t before, uint32_t after) { (void)key, (void)data, (void)size, (void)before, (void)after; }
void bg3_order_cache_flush(void) {}
unsigned bg3_order_cache_asked, bg3_order_cache_known;
ShadowModel *bg3_shadow_model(const float *p, const float *l, uint32_t v, const uint32_t *i, uint32_t n) { return (void)p, (void)l, (void)v, (void)i, (void)n, NULL; }
uint32_t bg3_shadow_model_to(ShadowModel *m, float error) { return (void)m, (void)error, 0; }
const uint32_t *bg3_shadow_model_index(const ShadowModel *m) { return (void)m, NULL; }
void bg3_shadow_model_free(ShadowModel *m) { (void)m; }
VkResult bg3_vk_alloc_for_models(VkDevice dev, const VkMemoryAllocateInfo *info, VkDeviceMemory *out) { return (void)dev, (void)info, (void)out, VK_ERROR_UNKNOWN; }

typedef struct { const char *what; int sways; VkVertexInputBindingDescription b[4]; VkVertexInputAttributeDescription a[12]; } Layout;
#define V VK_VERTEX_INPUT_RATE_VERTEX
#define I VK_VERTEX_INPUT_RATE_INSTANCE
#define ROWS(l, b) {l, b, VK_FORMAT_R32G32B32A32_SFLOAT, 0}, {l + 1, b, VK_FORMAT_R32G32B32A32_SFLOAT, 16}, {l + 2, b, VK_FORMAT_R32G32B32A32_SFLOAT, 32}
static const Layout layouts[] = {
    {"grass", 1, {{0, 24, V}, {1, 48, I}, {5, 48, I}}, {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, ROWS(1, 1), ROWS(4, 5), {7, 0, VK_FORMAT_R16G16_SFLOAT, 20}}},
    {"flowers", 1, {{0, 32, V}, {1, 48, I}, {5, 48, I}}, {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, ROWS(1, 1), ROWS(4, 5), {7, 0, VK_FORMAT_R16G16_SFLOAT, 24}}},
    {"a thing", 0, {{0, 24, V}, {4, 80, I}, {5, 48, I}}, {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, ROWS(1, 4), ROWS(4, 5), {7, 0, VK_FORMAT_R16G16_SFLOAT, 20}}},
    {"a thing with a color", 0, {{0, 24, V}, {4, 80, I}, {5, 48, I}}, {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, ROWS(1, 4), ROWS(4, 5), {7, 4, VK_FORMAT_R32G32B32A32_SFLOAT, 48}}},
    {"a figure", 0, {{1, 20, V}, {0, 8, V}}, {{0, 1, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 0, VK_FORMAT_R8G8B8A8_UNORM, 0}}},
    {"grass in another pass", 0, {{0, 24, V}, {1, 48, I}}, {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, ROWS(1, 1)}},
    {"more in the list", 0, {{0, 24, V}, {1, 48, I}, {5, 48, I}}, {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, ROWS(1, 1), ROWS(4, 5), {7, 5, VK_FORMAT_R16G16_SFLOAT, 40}}},
    {"a row is missing", 0, {{0, 24, V}, {1, 48, I}, {5, 48, I}}, {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, ROWS(1, 1), {4, 5, VK_FORMAT_R32G32B32A32_SFLOAT, 0}, {5, 5, VK_FORMAT_R32G32B32A32_SFLOAT, 16}}},
};
int main(void) {
    for (unsigned i = 0; i < sizeof layouts / sizeof *layouts; i++) {
        const Layout *l = &layouts[i];
        VkPipelineVertexInputStateCreateInfo v = {.pVertexBindingDescriptions = l->b, .pVertexAttributeDescriptions = l->a};
        while (v.vertexBindingDescriptionCount < 4 && l->b[v.vertexBindingDescriptionCount].stride) v.vertexBindingDescriptionCount++;
        while (v.vertexAttributeDescriptionCount < 12 && l->a[v.vertexAttributeDescriptionCount].format) v.vertexAttributeDescriptionCount++;
        const VkPipelineInputAssemblyStateCreateInfo a = {.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        const VkPipelineDepthStencilStateCreateInfo d = {.depthTestEnable = 1};
        const VkGraphicsPipelineCreateInfo in = {.pVertexInputState = &v, .pInputAssemblyState = &a, .pDepthStencilState = &d};
        const VkPipeline p = (VkPipeline)(uintptr_t)(0x1000 + i * 0x10);
        bg3_vk_index_pipeline(p, &in);
        const IndexState s = {.pipeline = bg3_vk_index_about(p)};
        if (bg3_vk_index_sways(&s) != l->sways) printf("%s: %d\n", l->what, !l->sways), assert(0);
        assert((s.pipeline & ANY_ORDER) != 0); // the rest of the mark is as before
    }
    puts("ok");
}
