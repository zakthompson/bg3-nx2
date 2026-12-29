// The far shadow map: which frames draw it, what is sent instead, and whether a point still finds its place in a map that is a
// frame old. The driver is made up; the numbers are those of the game's own matrices.
#include "../runtime/src/vk_far_shadow.c"
#include <assert.h>

int bg3_ab_off(const char *name) { (void)name; return 0; }
int bg3_chip_busy(void) { return 0; }

static uintptr_t g_next = 0x1000;
#define NEW(type) ((type)(g_next += 16))
#define CREATE(name, info, handle) \
    static VKAPI_ATTR VkResult VKAPI_CALL t_##name(VkDevice d, const info *in, const VkAllocationCallbacks *a, handle *out) { (void)d, (void)in, (void)a; return *out = NEW(handle), VK_SUCCESS; }
CREATE(layout, VkDescriptorSetLayoutCreateInfo, VkDescriptorSetLayout)
CREATE(buffer, VkBufferCreateInfo, VkBuffer)
CREATE(image, VkImageCreateInfo, VkImage)
CREATE(view, VkImageViewCreateInfo, VkImageView)
CREATE(framebuffer, VkFramebufferCreateInfo, VkFramebuffer)
CREATE(pool, VkCommandPoolCreateInfo, VkCommandPool)
CREATE(memory, VkMemoryAllocateInfo, VkDeviceMemory)
static VKAPI_ATTR VkResult VKAPI_CALL t_sets(VkDevice d, const VkDescriptorSetAllocateInfo *in, VkDescriptorSet *out) {
    (void)d;
    for (uint32_t i = 0; i < in->descriptorSetCount; i++) out[i] = NEW(VkDescriptorSet);
    return VK_SUCCESS;
}
static VKAPI_ATTR void VKAPI_CALL t_update(VkDevice d, uint32_t n, const VkWriteDescriptorSet *w, uint32_t c, const VkCopyDescriptorSet *x) { (void)d, (void)n, (void)w, (void)c, (void)x; }
static VKAPI_ATTR VkResult VKAPI_CALL t_bind(VkDevice d, VkBuffer b, VkDeviceMemory m, VkDeviceSize at) { return (void)d, (void)b, (void)m, (void)at, VK_SUCCESS; }
static uint8_t g_bytes[1 << 16];
static VKAPI_ATTR VkResult VKAPI_CALL t_map(VkDevice d, VkDeviceMemory m, VkDeviceSize at, VkDeviceSize n, VkMemoryMapFlags f, void **out) { return (void)d, (void)m, (void)n, (void)f, *out = g_bytes + at, VK_SUCCESS; }
static VKAPI_ATTR VkResult VKAPI_CALL t_begin(VkCommandBuffer cb, const VkCommandBufferBeginInfo *in) { return (void)cb, (void)in, VK_SUCCESS; }
static VKAPI_ATTR VkResult VKAPI_CALL t_end(VkCommandBuffer cb) { return (void)cb, VK_SUCCESS; }
static VKAPI_ATTR void VKAPI_CALL t_pass(VkCommandBuffer cb, const VkRenderPassBeginInfo *in, VkSubpassContents c) { (void)cb, (void)in, (void)c; }
static VKAPI_ATTR void VKAPI_CALL t_bind_sets(VkCommandBuffer cb, VkPipelineBindPoint p, VkPipelineLayout l, uint32_t f, uint32_t n, const VkDescriptorSet *s, uint32_t k, const uint32_t *o) {
    (void)cb, (void)p, (void)l, (void)f, (void)n, (void)s, (void)k, (void)o;
}
static VKAPI_ATTR void VKAPI_CALL t_needs(VkDevice d, VkImage i, VkMemoryRequirements *r) { (void)d, (void)i, *r = (VkMemoryRequirements){1 << 21, 4096, 1}; }
static VKAPI_ATTR VkResult VKAPI_CALL t_bind_image(VkDevice d, VkImage i, VkDeviceMemory m, VkDeviceSize at) { return (void)d, (void)i, (void)m, (void)at, VK_SUCCESS; }
static VKAPI_ATTR VkResult VKAPI_CALL t_buffers(VkDevice d, const VkCommandBufferAllocateInfo *in, VkCommandBuffer *out) {
    (void)d;
    for (uint32_t i = 0; i < in->commandBufferCount; i++) out[i] = NEW(VkCommandBuffer);
    return VK_SUCCESS;
}
static VKAPI_ATTR void VKAPI_CALL t_barrier(VkCommandBuffer cb, VkPipelineStageFlags s, VkPipelineStageFlags t, VkDependencyFlags f, uint32_t a, const VkMemoryBarrier *b, uint32_t c, const VkBufferMemoryBarrier *e,
                                            uint32_t g, const VkImageMemoryBarrier *h) { (void)cb, (void)s, (void)t, (void)f, (void)a, (void)b, (void)c, (void)e, (void)g, (void)h; }
static uint32_t g_copied_layers;
static VKAPI_ATTR void VKAPI_CALL t_copy(VkCommandBuffer cb, VkImage a, VkImageLayout x, VkImage b, VkImageLayout y, uint32_t n, const VkImageCopy *c) {
    (void)cb, (void)a, (void)x, (void)b, (void)y, (void)n;
    g_copied_layers = g_copied_layers * 100 + c->srcSubresource.baseArrayLayer * 10 + c->dstSubresource.baseArrayLayer;
}
static VkCommandBuffer g_sent[16];
static uint32_t g_sent_n;
static VKAPI_ATTR VkResult VKAPI_CALL t_submit(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence f) {
    (void)q, (void)f, g_sent_n = 0;
    for (uint32_t i = 0; i < n; i++) for (uint32_t k = 0; k < s[i].commandBufferCount; k++) g_sent[g_sent_n++] = s[i].pCommandBuffers[k];
    return VK_SUCCESS;
}
static VKAPI_ATTR VkResult VKAPI_CALL t_submit2(VkQueue q, uint32_t n, const VkSubmitInfo2 *s, VkFence f) {
    (void)q, (void)f, g_sent_n = 0;
    for (uint32_t i = 0; i < n; i++) for (uint32_t k = 0; k < s[i].commandBufferInfoCount; k++) g_sent[g_sent_n++] = s[i].pCommandBufferInfos[k].commandBuffer;
    return VK_SUCCESS;
}
static VKAPI_ATTR VkResult VKAPI_CALL t_present(VkQueue q, const VkPresentInfoKHR *p) { return (void)q, (void)p, VK_SUCCESS; }
static VKAPI_ATTR void VKAPI_CALL t_types(VkPhysicalDevice g, VkPhysicalDeviceMemoryProperties *p) { (void)g, *p = (VkPhysicalDeviceMemoryProperties){.memoryTypeCount = 1, .memoryTypes = {{VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0}}}; }
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL t_get(VkDevice d, const char *name) {
    (void)d;
#define F(vk, f) if (!strcmp(name, #vk)) return (PFN_vkVoidFunction)f
    F(vkCreateCommandPool, t_pool); F(vkCreateImage, t_image); F(vkGetImageMemoryRequirements, t_needs); F(vkAllocateMemory, t_memory); F(vkBindImageMemory, t_bind_image);
    F(vkAllocateCommandBuffers, t_buffers); F(vkBeginCommandBuffer, t_begin); F(vkEndCommandBuffer, t_end); F(vkCmdPipelineBarrier, t_barrier); F(vkCmdCopyImage, t_copy);
    return NULL;
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL t_get_instance(VkInstance i, const char *name) { (void)i; return !strcmp(name, "vkGetPhysicalDeviceMemoryProperties") ? (PFN_vkVoidFunction)t_types : NULL; }
#define OF(vk, f) ((PFN_##vk)bg3_vk_far_function(#vk, (PFN_vkVoidFunction)f))

static const float ROWS[12] = {0.877617f, 0.2025868f, 0.4344502f, 0, -1.490116e-08f, 0.9063084f, -0.4226171f, 0, -0.4793625f, 0.370896f, 0.7953916f, 0};
static const float SCALE[2][2] = {{0.1277588f, -0.0102221f}, {0.02354458f, -0.007548729f}};
static float *g_view[2], *g_sun;
static void constants(int cascade, const float position[3]) { // as the game writes them for a frame
    float *v = g_view[cascade], *m = g_sun + 16 + 16 * cascade;
    const float s = SCALE[cascade][0], z = SCALE[cascade][1];
    memset(v, 0, VIEW);
    memcpy(v, ROWS, sizeof ROWS), memcpy(v + 12, position, 12);
    v[15] = 1, v[16] = v[21] = s, v[26] = z, v[30] = v[31] = 1;
    for (int i = 0; i < 3; i++) m[4 * i] = s / 2 * ROWS[4 * i], m[4 * i + 1] = -s / 2 * ROWS[4 * i + 1], m[4 * i + 2] = z * ROWS[4 * i + 2], m[4 * i + 3] = 0;
    m[12] = s / 2 * position[0] + 0.5f, m[13] = -s / 2 * position[1] + 0.5f, m[14] = z * position[2] + 1, m[15] = 1;
}
static void place(const float *m, const float p[3], float out[3]) { for (int i = 0; i < 3; i++) out[i] = m[i] * p[0] + m[4 + i] * p[1] + m[8 + i] * p[2] + m[12 + i]; }

int main(void) {
    setenv("BG3_FAR_SHADOW", "2", 1), setenv("BG3_FAR_SHADOW_ALWAYS", "1", 1);
    PFN_vkCreateDescriptorSetLayout layout = OF(vkCreateDescriptorSetLayout, t_layout);
    PFN_vkAllocateDescriptorSets sets = OF(vkAllocateDescriptorSets, t_sets);
    PFN_vkUpdateDescriptorSets update = OF(vkUpdateDescriptorSets, t_update);
    PFN_vkCreateBuffer buffer = OF(vkCreateBuffer, t_buffer);
    PFN_vkBindBufferMemory bind = OF(vkBindBufferMemory, t_bind);
    PFN_vkMapMemory map = OF(vkMapMemory, t_map);
    PFN_vkCreateImage image = OF(vkCreateImage, t_image);
    PFN_vkCreateImageView view = OF(vkCreateImageView, t_view);
    PFN_vkCreateFramebuffer framebuffer = OF(vkCreateFramebuffer, t_framebuffer);
    PFN_vkBeginCommandBuffer begin = OF(vkBeginCommandBuffer, t_begin);
    PFN_vkCmdBeginRenderPass pass = OF(vkCmdBeginRenderPass, t_pass);
    PFN_vkCmdBindDescriptorSets bind_sets = OF(vkCmdBindDescriptorSets, t_bind_sets);
    PFN_vkQueueSubmit submit = OF(vkQueueSubmit, t_submit);
    PFN_vkQueueSubmit2 submit2 = OF(vkQueueSubmit2, t_submit2);
    PFN_vkQueuePresentKHR present = OF(vkQueuePresentKHR, t_present);
    VkDevice dev = NEW(VkDevice);
    bg3_vk_far_device(t_get_instance, t_get, NULL, NULL, dev, 0);

    // Bindings in no order, with one that isn't dynamic and one that is never written.
    const VkDescriptorType D = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, U = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    const VkDescriptorSetLayoutBinding camera[] = {{5, D, 1, 1, NULL}, {2, D, 1, 1, NULL}, {0, D, 1, 1, NULL}, {1, U, 1, 1, NULL}}, light[] = {{26, D, 1, 1, NULL}, {3, D, 2, 1, NULL}};
    VkDescriptorSetLayout l[2];
    layout(dev, &(VkDescriptorSetLayoutCreateInfo){.bindingCount = 4, .pBindings = camera}, NULL, &l[0]);
    layout(dev, &(VkDescriptorSetLayoutCreateInfo){.bindingCount = 2, .pBindings = light}, NULL, &l[1]);
    VkDescriptorSet s[2];
    sets(dev, &(VkDescriptorSetAllocateInfo){.descriptorSetCount = 2, .pSetLayouts = l}, s);
    VkBuffer b;
    VkDeviceMemory m = NEW(VkDeviceMemory);
    buffer(dev, &(VkBufferCreateInfo){.size = 1 << 15, .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT}, NULL, &b);
    bind(dev, b, m, 4096);
    void *start;
    map(dev, m, 256, VK_WHOLE_SIZE, 0, &start);
    const VkDescriptorBufferInfo info[] = {{b, 0, VIEW}, {b, 0, VIEW + 32}, {b, 512, SUN + 32}, {b, 0, 32}};
    const VkWriteDescriptorSet w[] = {{.dstSet = s[0], .dstBinding = 5, .descriptorCount = 1, .descriptorType = D, .pBufferInfo = &info[0]},
                                      {.dstSet = s[0], .dstBinding = 2, .descriptorCount = 1, .descriptorType = D, .pBufferInfo = &info[1]},
                                      {.dstSet = s[0], .dstBinding = 0, .descriptorCount = 1, .descriptorType = D, .pBufferInfo = &info[3]},
                                      {.dstSet = s[1], .dstBinding = 26, .descriptorCount = 1, .descriptorType = D, .pBufferInfo = &info[2]}};
    update(dev, 4, w, 0, NULL);
    g_view[0] = (float *)(void *)(g_bytes + 4096 + 1024), g_view[1] = (float *)(void *)(g_bytes + 4096 + 2048), g_sun = (float *)(void *)(g_bytes + 4096 + 512 + 8192);

    VkImage depth;
    image(dev, &(VkImageCreateInfo){.format = VK_FORMAT_D16_UNORM, .extent = {1024, 1024, 1}, .mipLevels = 1, .arrayLayers = 4, .samples = VK_SAMPLE_COUNT_1_BIT, .usage = 0x27}, NULL, &depth);
    VkFramebuffer f[2];
    for (uint32_t i = 0; i < 2; i++) {
        VkImageView v;
        view(dev, &(VkImageViewCreateInfo){.image = depth, .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, i, 1}}, NULL, &v);
        framebuffer(dev, &(VkFramebufferCreateInfo){.attachmentCount = 1, .pAttachments = &v}, NULL, &f[i]);
    }
    VkCommandBuffer cb[4], part[2];
    for (int i = 0; i < 4; i++) cb[i] = NEW(VkCommandBuffer); // near, far, the lighting, something else
    for (int i = 0; i < 2; i++) part[i] = NEW(VkCommandBuffer); // more parts of the far one
    const float texel = 2 / SCALE[1][0] / 1024, point[3] = {3, -7, 11};
    float at[3] = {-101.3697f, -4.645393f, 123.2706f}, drawn_at[3] = {0};
    int taken = 0, drawn = 0;
    for (int frame = 0; frame < 40; frame++) {
        const float steps[3] = {(float)(frame % 3), (float)(frame % 2), (float)(frame % 4 == 1)};
        for (int i = 0; i < 3; i++) at[i] += steps[i] * texel * (frame == 20 ? 100 : 1); // in frame 20 the player is somewhere else
        const int strange = frame == 30; // the light's matrix isn't of this map
        constants(0, at), constants(1, at);
        if (strange) g_sun[32] *= 1.5f;
        float asked[3], original[16];
        memcpy(original, g_sun + 32, sizeof original);
        for (int i = 0; i < 4; i++) {
            begin(cb[i], &(VkCommandBufferBeginInfo){0});
            if (i < 2) pass(cb[i], &(VkRenderPassBeginInfo){.framebuffer = f[i], .renderArea = {{0, 0}, {1024, 1024}}}, VK_SUBPASS_CONTENTS_INLINE);
            if (i < 2) bind_sets(cb[i], VK_PIPELINE_BIND_POINT_GRAPHICS, NULL, 0, 1, &s[0], 3, (uint32_t[]){64, i ? 2048 : 1024, 4000}); // bindings 0, 2, 5
            if (i == 2) bind_sets(cb[i], VK_PIPELINE_BIND_POINT_COMPUTE, NULL, 0, 2, s, 6, (uint32_t[]){64, 1024, 4000, 1, 2, 8192});
        }
        const uint32_t parts = frame % 8 > 3 ? 2 : 0; // how many more parts
        for (uint32_t i = 0; i < 2; i++) {
            begin(part[i], &(VkCommandBufferBeginInfo){0});
            pass(part[i], &(VkRenderPassBeginInfo){.framebuffer = f[1], .renderArea = {{0, 0}, {1024, 1024}}}, VK_SUBPASS_CONTENTS_INLINE);
            bind_sets(part[i], VK_PIPELINE_BIND_POINT_GRAPHICS, NULL, 0, 1, &s[0], 3, (uint32_t[]){64, 2048, 4000});
        }
        bg3_vk_far_hold = frame == 11;
        const uint32_t before = g_sent_n = 0;
        (void)before;
        if (frame < 25) {
            const VkCommandBuffer all[5] = {cb[0], cb[1], parts ? part[0] : cb[2], part[1], cb[2]};
            const VkSubmitInfo in[2] = {{.commandBufferCount = 1, .pCommandBuffers = &cb[3]}, {.commandBufferCount = 3 + parts, .pCommandBuffers = all}};
            submit(NULL, 2, in, VK_NULL_HANDLE);
        } else {
            const VkCommandBuffer all[6] = {cb[3], cb[0], cb[1], parts ? part[0] : cb[2], part[1], cb[2]};
            VkCommandBufferSubmitInfo c[6];
            for (int i = 0; i < 6; i++) c[i] = (VkCommandBufferSubmitInfo){.commandBuffer = all[i]};
            const VkSubmitInfo2 in[2] = {{.commandBufferInfoCount = 1, .pCommandBufferInfos = c}, {.commandBufferInfoCount = 3 + parts, .pCommandBufferInfos = c + 1}};
            submit2(NULL, 2, in, VK_NULL_HANDLE);
        }
        assert(g_sent[0] == cb[3] && g_sent[1] == cb[0] && g_sent[g_sent_n - 1] == cb[2]);
        if (strange) assert(g_sent_n == 4 + parts && g_sent[2] == cb[1] && !memcmp(original, g_sun + 32, sizeof original)); // as if we weren't there
        else if (g_sent[2] == cb[1]) {
            assert(g_sent_n == 5 + parts && g_sent[3 + parts] == g_far.save && (!parts || (g_sent[3] == part[0] && g_sent[4] == part[1])) && !memcmp(original, g_sun + 32, sizeof original));
            memcpy(drawn_at, at, sizeof at), drawn++;
        } else {
            assert(g_sent_n == 4 && g_sent[2] == g_far.restore && frame != 20 && frame != 11 && frame != 31);
            float now[16];
            memcpy(now, g_sun + 32, sizeof now);
            constants(1, drawn_at); // where the point was in the map that we keep
            place(g_sun + 32, point, asked);
            float got[3];
            place(now, point, got);
            for (int i = 0; i < 3; i++) assert(fabsf(got[i] - asked[i]) < 1e-5f); // a hundredth of a texel
            taken++;
        }
        present(NULL, NULL);
    }
    printf("drawn %d, taken over %d, ", drawn, taken);
    assert(taken == 18 && drawn == 21 && g_copied_layers == 1001 && !g_broken);
    puts("ok");
}
