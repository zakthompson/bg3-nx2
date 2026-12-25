// A record of which image each GPU pass reads and writes, to find out where a wrong picture comes from.
//
// BG3_VK_TRACE=<file>: images, views and render passes are written to it as they are made. When a file <file>.go appears,
// the commands of the next three frames are written as well. tools/vk_trace.py makes a list of passes from it.
// If the folder <file>.shaders exists, every pipeline's shaders go there.
// If <file>.go isn't empty, every large image and every volume that a pass of the second frame writes is saved after that pass, as
// <file>.N.raw. If <file>.go holds "indices", the index data of every indexed draw goes to <file>.idx instead (index_draw).
// If it holds "shadows", every pass of six frames that writes nothing but depth gets a line "depth": where it drew and a hash of what was
// there afterwards, to see which shadow maps come out the same again.
// Saving images copies them without regard to their layout, which MoltenVK doesn't mind.
#include "vk_trace.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <vulkan/vulkan.h>

typedef uint64_t (*Fn10)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
#define P(type, a) ((const type *)(uintptr_t)(a))
#define X "%llx"
#define H(h) ((unsigned long long)(uintptr_t)(h))
static uint64_t handle(uint64_t a) { return a ? *P(uint64_t, a) : 0; }

static FILE *g_out;
static char g_go[1024];
static int g_frames; // left to record
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

// What each descriptor set holds: images, and buffers of constants (their buffer in imageView, offset in sampler, size in imageLayout).
typedef struct { uint32_t binding, element, type; VkDescriptorImageInfo image; } Slot;
typedef struct { uint64_t set; Slot *slot; uint32_t n, cap; } Set;
enum { SETS = 1 << 20 };
static Set *g_sets;
static Set *find_set(uint64_t set) {
    uint64_t i = set * 0x9e3779b97f4a7c15ull >> 44;
    while (g_sets[i].set && g_sets[i].set != set) i = (i + 1) & (SETS - 1);
    g_sets[i].set = set;
    return &g_sets[i];
}
static void put(uint64_t set, uint32_t binding, uint32_t element, uint32_t type, const VkDescriptorImageInfo *image) {
    Set *s = find_set(set);
    uint32_t i = 0;
    while (i < s->n && (s->slot[i].binding != binding || s->slot[i].element != element)) i++;
    if (i == s->n && s->n++ == s->cap) s->slot = realloc(s->slot, (s->cap = s->cap * 2 + 8) * sizeof *s->slot);
    s->slot[i] = (Slot){binding, element, type, *image};
}
static int holds_image(uint32_t type) { return type == 1 || type == 2 || type == 3 || type == 10; }
static int holds_constants(uint32_t type) { return type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER || type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC; }

// ---- Saving images
typedef struct { uint64_t key, value[8]; } Entry; // images: width, height, format; views: image; framebuffers: views
enum { ENTRIES = 1 << 18 };
static Entry *g_entry;
static uint64_t *entry(uint64_t key) {
    uint64_t i = key * 0x9e3779b97f4a7c15ull >> 46;
    while (g_entry[i].key && g_entry[i].key != key) i = (i + 1) & (ENTRIES - 1);
    g_entry[i].key = key;
    return g_entry[i].value;
}
static struct {
    VkDevice dev;
    VkBuffer buf;
    uint8_t *bytes;
    size_t used;
    int on, n, shadows; // shadows: only hashes of depth
    struct { size_t at, size; uint64_t image; int frame; uint32_t layer, mip; VkRect2D area; } saved[1024];
    PFN_vkCmdPipelineBarrier barrier;
    PFN_vkCmdCopyImageToBuffer copy;
    PFN_vkDeviceWaitIdle idle;
} g_save;
enum { SAVE_ROOM = 900 << 20 };
typedef struct {
    uint64_t cb, framebuffer, sets[8], drawn[8];
    VkRect2D area;
    uint32_t dynamic[8][8]; // offsets of the constants, by set
    struct { uint32_t set, binding, size; uint64_t buffer, at; } constants[16]; // of the first draw of a pass
    int constants_n, counted;
} Recording;
static Recording g_recording[256];
static Recording *recording(uint64_t cb) {
    for (int i = 0;; i++)
        if (i == 255 || !g_recording[i].cb || g_recording[i].cb == cb) {
            g_recording[i].cb = cb;
            return &g_recording[i];
        }
}
static void save_image(uint64_t cb, uint64_t image) {
    const uint64_t *i = entry(image);
    uint32_t w = (uint32_t)i[0], h = (uint32_t)i[1], format = (uint32_t)i[2], d = (uint32_t)i[3];
    size_t texel = format == 9 || format == 70 ? 1 : format == 16 || format == 76 || format == 70 ? 2 : format == 97 ? 8 : 4, size = (size_t)w * h * d * texel;
    if ((d <= 1 && (w < 640 || h < 360) && !(format == 9 && w >= 72)) || w > 1920 || (format >= 124 && format <= 130) || g_save.used + size > SAVE_ROOM || g_save.n == 1024) return;
    VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT};
    g_save.barrier((VkCommandBuffer)cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &b, 0, NULL, 0, NULL);
    VkBufferImageCopy c = {.bufferOffset = g_save.used, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {w, h, d}};
    g_save.copy((VkCommandBuffer)cb, (VkImage)image, VK_IMAGE_LAYOUT_GENERAL, g_save.buf, 1, &c);
    fprintf(g_out, "cb " X " saved %d " X "\n", H(cb), g_save.n, H(image));
    g_save.saved[g_save.n].at = g_save.used, g_save.saved[g_save.n].size = size, g_save.saved[g_save.n++].image = image;
    g_save.used += (size + 255) & ~(size_t)255;
}
static void save_depth(const Recording *r) {
    const uint64_t *view = entry(entry(r->framebuffer)[0]), format = entry(view[0])[2], w = r->area.extent.width, h = r->area.extent.height;
    const size_t size = (size_t)w * h * (format == VK_FORMAT_D16_UNORM ? 2 : 4);
    if (entry(r->framebuffer)[1] || (format != VK_FORMAT_D16_UNORM && format != VK_FORMAT_D32_SFLOAT) || g_save.used + size > SAVE_ROOM || g_save.n == 1024) return;
    VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT};
    g_save.barrier((VkCommandBuffer)r->cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &b, 0, NULL, 0, NULL);
    VkBufferImageCopy c = {.bufferOffset = g_save.used, .imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, (uint32_t)view[2], (uint32_t)view[1], 1},
                           .imageOffset = {r->area.offset.x, r->area.offset.y, 0}, .imageExtent = {(uint32_t)w, (uint32_t)h, 1}};
    g_save.copy((VkCommandBuffer)r->cb, (VkImage)view[0], VK_IMAGE_LAYOUT_GENERAL, g_save.buf, 1, &c);
    g_save.saved[g_save.n].at = g_save.used, g_save.saved[g_save.n].size = size, g_save.saved[g_save.n].image = view[0], g_save.saved[g_save.n].area = r->area;
    g_save.saved[g_save.n].layer = (uint32_t)view[1], g_save.saved[g_save.n].mip = (uint32_t)view[2], g_save.saved[g_save.n++].frame = g_frames;
    g_save.used += (size + 255) & ~(size_t)255;
}
static void write_depth(void) {
    g_save.idle(g_save.dev);
    for (int i = 0; i < g_save.n; i++) {
        uint64_t hash = 14695981039346656037ull, empty = 1;
        const uint32_t *p = (const uint32_t *)(const void *)(g_save.bytes + g_save.saved[i].at);
        for (size_t k = 0; k < g_save.saved[i].size / 4; k++) hash = (hash ^ p[k]) * 1099511628211ull, hash ^= hash >> 29, empty &= p[k] == p[0];
        const VkRect2D a = g_save.saved[i].area;
        // How much of it is different from the last time it was drawn there
        int last = i - 1;
        while (last >= 0 && (g_save.saved[last].image != g_save.saved[i].image || g_save.saved[last].layer != g_save.saved[i].layer || memcmp(&g_save.saved[last].area, &a, sizeof a))) last--;
        size_t other = 0;
        const size_t texel = g_save.saved[i].size / ((size_t)a.extent.width * a.extent.height), texels = g_save.saved[i].size / texel;
        for (size_t k = 0; last >= 0 && k < texels; k++) other += memcmp((const uint8_t *)p + k * texel, g_save.bytes + g_save.saved[last].at + k * texel, texel) != 0;
        fprintf(g_out, "depth %d " X " layer %u mip %u at %d,%d size %ux%u hash %016llx changed %.2f%%%s\n", g_save.saved[i].frame, H(g_save.saved[i].image), g_save.saved[i].layer, g_save.saved[i].mip,
                a.offset.x, a.offset.y, a.extent.width, a.extent.height, (unsigned long long)hash, last < 0 ? -1.0 : 100.0 * (double)other / (double)texels, empty ? " empty" : "");
    }
    fprintf(stderr, "[vk] trace: %d shadow maps\n", g_save.n);
    g_save.on = 0;
}
static void write_saved(void) {
    if (g_save.shadows) {
        write_depth();
        return;
    }
    g_save.idle(g_save.dev);
    for (int i = 0; i < g_save.n; i++) {
        char path[1100];
        snprintf(path, sizeof path, "%.*s.%d.raw", (int)strlen(g_go) - 3, g_go, i);
        FILE *f = fopen(path, "wb");
        if (!f) break;
        fwrite(g_save.bytes + g_save.saved[i].at, 1, g_save.saved[i].size, f);
        fclose(f);
    }
    fprintf(stderr, "[vk] trace: saved %d images\n", g_save.n);
    g_save.on = 0;
}
void vk_trace_device(PFN_vkGetInstanceProcAddr gipa, PFN_vkGetDeviceProcAddr gdpa, VkInstance instance, VkPhysicalDevice pd, VkDevice dev) {
    if (!g_out || g_save.dev) return;
#define DEV(name) PFN_##name name = (PFN_##name)gdpa(dev, #name)
    DEV(vkCreateBuffer); DEV(vkGetBufferMemoryRequirements); DEV(vkAllocateMemory); DEV(vkBindBufferMemory); DEV(vkMapMemory);
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = SAVE_ROOM, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    if (vkCreateBuffer(dev, &bi, NULL, &g_save.buf)) return;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev, g_save.buf, &req);
    VkPhysicalDeviceMemoryProperties mp;
    ((PFN_vkGetPhysicalDeviceMemoryProperties)gipa(instance, "vkGetPhysicalDeviceMemoryProperties"))(pd, &mp);
    const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t type = 0;
    while (type < mp.memoryTypeCount && !((req.memoryTypeBits >> type & 1) && (mp.memoryTypes[type].propertyFlags & want) == want)) type++;
    VkMemoryAllocateInfo mi = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = type};
    VkDeviceMemory mem;
    if (type == mp.memoryTypeCount || vkAllocateMemory(dev, &mi, NULL, &mem) || vkBindBufferMemory(dev, g_save.buf, mem, 0) ||
        vkMapMemory(dev, mem, 0, VK_WHOLE_SIZE, 0, (void **)&g_save.bytes)) return;
    g_save.barrier = (PFN_vkCmdPipelineBarrier)gdpa(dev, "vkCmdPipelineBarrier");
    g_save.copy = (PFN_vkCmdCopyImageToBuffer)gdpa(dev, "vkCmdCopyImageToBuffer");
    g_save.idle = (PFN_vkDeviceWaitIdle)gdpa(dev, "vkDeviceWaitIdle");
    g_save.dev = dev;
}

// Index data: each range that is drawn goes to <file>.idx once, as 6 numbers of 64 bits (its number, buffer, place in the buffer,
// count, bytes per index, whether the CPU can see it) and the indices. The draws name it by its number.
// The vertex buffers of these draws go to <file>.vtx: the buffer, where it was bound, how many bytes follow, and from there to its end.
static struct { FILE *f, *vertices; int n, buffers; struct { uint64_t buffer, at; uint32_t count, bytes; } seen[65536]; uint64_t vertex[65536][2]; } g_idx;
static struct { uint64_t cb, buffer, at; uint32_t bytes; uint64_t vertex[8][2]; } g_bound[256];
static void vertex_bind(uint64_t cb, uint32_t first, uint32_t count, const uint64_t *buffer, const uint64_t *at) {
    int i = 0;
    while (i < 255 && g_bound[i].cb && g_bound[i].cb != cb) i++;
    g_bound[i].cb = cb;
    for (uint32_t j = 0; j < count && first + j < 8; j++) g_bound[i].vertex[first + j][0] = buffer[j], g_bound[i].vertex[first + j][1] = at[j];
}
static void vertex_draw(uint64_t cb) {
    int i = 0;
    while (i < 255 && g_bound[i].cb && g_bound[i].cb != cb) i++;
    if (!g_idx.vertices || g_bound[i].cb != cb) return;
    fprintf(g_out, "cb " X " vertices", H(cb));
    for (int j = 0; j < 8; j++) {
        const uint64_t b = g_bound[i].vertex[j][0], at = g_bound[i].vertex[j][1];
        if (!b) continue;
        fprintf(g_out, " %d:" X ":%llu", j, H(b), H(at));
        int n = 0;
        while (n < g_idx.buffers && (g_idx.vertex[n][0] != b || g_idx.vertex[n][1] != at)) n++;
        if (n < g_idx.buffers || n == 65536) continue;
        g_idx.vertex[n][0] = b, g_idx.vertex[n][1] = at, g_idx.buffers++;
        const uint64_t *e = entry(b), memory = e[6], base = memory ? entry(memory)[5] : 0;
        const uint64_t head[3] = {b, at, base && e[4] > at ? e[4] - at : 0};
        fwrite(head, sizeof head, 1, g_idx.vertices);
        if (head[2]) fwrite((const void *)(base + entry(b)[7] + at), 1, head[2], g_idx.vertices);
    }
    fputc('\n', g_out);
}
static void index_bind(uint64_t cb, uint64_t buffer, uint64_t at, uint32_t type) {
    int i = 0;
    while (i < 255 && g_bound[i].cb && g_bound[i].cb != cb) i++;
    g_bound[i].cb = cb, g_bound[i].buffer = buffer, g_bound[i].at = at, g_bound[i].bytes = type == VK_INDEX_TYPE_UINT32 ? 4 : 2;
}
static int index_draw(uint64_t cb, uint32_t count, uint32_t first) {
    int i = 0, n = 0;
    while (i < 255 && g_bound[i].cb && g_bound[i].cb != cb) i++;
    if (!g_idx.f || g_bound[i].cb != cb || !count) return -1;
    const uint32_t bytes = g_bound[i].bytes;
    const uint64_t buffer = g_bound[i].buffer, at = g_bound[i].at + (uint64_t)first * bytes;
    while (n < g_idx.n && (g_idx.seen[n].buffer != buffer || g_idx.seen[n].at != at || g_idx.seen[n].count != count || g_idx.seen[n].bytes != bytes)) n++;
    if (n < g_idx.n || n == 65536) return n;
    g_idx.seen[n].buffer = buffer, g_idx.seen[n].at = at, g_idx.seen[n].count = count, g_idx.seen[n].bytes = bytes, g_idx.n++;
    const uint64_t memory = entry(buffer)[6], base = memory ? entry(memory)[5] : 0;
    const uint64_t head[6] = {(uint64_t)n, buffer, at, count, bytes, base != 0};
    fwrite(head, sizeof head, 1, g_idx.f);
    if (base) fwrite((const void *)(base + entry(buffer)[7] + at), bytes, count, g_idx.f);
    return n;
}

static void image_barrier(uint64_t cb, uint64_t image, int from, int to, unsigned long long src, unsigned long long dst, uint64_t src_stage, uint64_t dst_stage) {
    fprintf(g_out, "cb " X " barrier " X " layout %d>%d access %llx>%llx stage " X ">" X "\n", H(cb), H(image), from, to, src, dst, H(src_stage), H(dst_stage));
}

#define TRACED(F) \
    F(vkCreateShaderModule) F(vkDestroyShaderModule) F(vkCreateComputePipelines) F(vkCreateGraphicsPipelines) \
    F(vkCreateImage) F(vkDestroyImage) F(vkBindImageMemory) F(vkBindImageMemory2) F(vkBindImageMemory2KHR) F(vkCreateImageView) \
    F(vkCreateFramebuffer) F(vkCreateRenderPass) F(vkCreateBuffer) F(vkMapMemory) F(vkBindBufferMemory) F(vkBindBufferMemory2) \
    F(vkBindBufferMemory2KHR) F(vkAllocateDescriptorSets) F(vkUpdateDescriptorSets) \
    F(vkUpdateDescriptorSetWithTemplate) F(vkQueueSubmit) F(vkQueueSubmit2KHR) F(vkBeginCommandBuffer) \
    F(vkCmdExecuteCommands) F(vkCmdBeginRenderPass) F(vkCmdEndRenderPass) F(vkCmdBindPipeline) F(vkCmdBindDescriptorSets) \
    F(vkCmdPipelineBarrier) F(vkCmdPipelineBarrier2KHR) F(vkCmdSetEvent2KHR) F(vkCmdWaitEvents2KHR) F(vkCmdDispatch) \
    F(vkCmdDispatchIndirect) F(vkCmdBindIndexBuffer) F(vkCmdBindVertexBuffers) F(vkCmdDraw) F(vkCmdDrawIndexed) F(vkCmdDrawIndirect) F(vkCmdDrawIndexedIndirect) F(vkCmdCopyImage) \
    F(vkCmdBlitImage) F(vkCmdClearColorImage) F(vkCmdClearDepthStencilImage) F(vkCmdResolveImage) F(vkCmdCopyBufferToImage) \
    F(vkCmdCopyImageToBuffer)
#define ID(name) T_##name,
enum { TRACED(ID) COUNT };
#define NAME(name) #name,
static const char *const g_name[] = {TRACED(NAME)};
typedef struct { int id; Fn10 fn; } Traced;

// Shaders: <file>.shaders/<pipeline>.<stage>.spv, if that folder exists.
static void write_shader(uint64_t pipeline, const VkPipelineShaderStageCreateInfo *stage) {
    const uint64_t *m = entry(H(stage->module));
    if (!m[0]) return;
    char path[1100];
    snprintf(path, sizeof path, "%.*s.shaders/" X ".%x.spv", (int)strlen(g_go) - 3, g_go, H(pipeline), stage->stage);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite((const void *)m[0], 1, m[1], f);
    fclose(f);
}
static void made(int id, const uint64_t *a) {
    switch (id) {
    case T_vkCreateShaderModule: {
        const VkShaderModuleCreateInfo *i = P(VkShaderModuleCreateInfo, a[1]);
        uint64_t *m = entry(handle(a[3]));
        void *code = malloc(i->codeSize);
        if (code) memcpy(code, i->pCode, i->codeSize);
        m[0] = (uint64_t)code, m[1] = i->codeSize;
        break;
    }
    case T_vkCreateComputePipelines:
        for (uint32_t i = 0; i < (uint32_t)a[2]; i++) write_shader(P(uint64_t, a[5])[i], &P(VkComputePipelineCreateInfo, a[3])[i].stage);
        break;
    case T_vkCreateGraphicsPipelines:
        for (uint32_t i = 0; i < (uint32_t)a[2]; i++) {
            const VkGraphicsPipelineCreateInfo *g = &P(VkGraphicsPipelineCreateInfo, a[3])[i];
            for (uint32_t j = 0; j < g->stageCount; j++) write_shader(P(uint64_t, a[5])[i], &g->pStages[j]);
            const VkPipelineVertexInputStateCreateInfo *v = g->pVertexInputState;
            fprintf(g_out, "graphics " X " renderpass " X " topology %d cull %u bias %u stages", H(P(uint64_t, a[5])[i]), H(g->renderPass), g->pInputAssemblyState ? (int)g->pInputAssemblyState->topology : -1,
                    g->pRasterizationState ? g->pRasterizationState->cullMode : 0, g->pRasterizationState ? g->pRasterizationState->depthBiasEnable : 0);
            for (uint32_t j = 0; j < g->stageCount; j++) fprintf(g_out, " %x:" X, g->pStages[j].stage, H(g->pStages[j].module));
            for (uint32_t j = 0; v && j < v->vertexBindingDescriptionCount; j++)
                fprintf(g_out, " binding %u:%u:%d", v->pVertexBindingDescriptions[j].binding, v->pVertexBindingDescriptions[j].stride, v->pVertexBindingDescriptions[j].inputRate);
            for (uint32_t j = 0; v && j < v->vertexAttributeDescriptionCount; j++) // location, binding, format, offset
                fprintf(g_out, " attribute %u:%u:%d:%u", v->pVertexAttributeDescriptions[j].location, v->pVertexAttributeDescriptions[j].binding, v->pVertexAttributeDescriptions[j].format, v->pVertexAttributeDescriptions[j].offset);
            fputc('\n', g_out);
        }
        break;
    case T_vkCreateImage: {
        const VkImageCreateInfo *i = P(VkImageCreateInfo, a[1]);
        uint64_t *e = entry(handle(a[3]));
        e[0] = i->extent.width, e[1] = i->extent.height, e[2] = (uint64_t)i->format, e[3] = i->extent.depth;
        if (!(i->usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT))) break;
        fprintf(g_out, "image " X " %ux%ux%u format %d mips %u layers %u usage %x flags %x\n", H(handle(a[3])), i->extent.width, i->extent.height,
                i->extent.depth, i->format, i->mipLevels, i->arrayLayers, i->usage, i->flags);
        break;
    }
    case T_vkBindImageMemory: fprintf(g_out, "bind " X " " X " " X "\n", H(a[1]), H(a[2]), H(a[3])); break;
    case T_vkBindImageMemory2: case T_vkBindImageMemory2KHR:
        for (uint32_t i = 0; i < (uint32_t)a[1]; i++) {
            const VkBindImageMemoryInfo *b = P(VkBindImageMemoryInfo, a[2]) + i;
            fprintf(g_out, "bind " X " " X " " X "\n", H(b->image), H(b->memory), H(b->memoryOffset));
        }
        break;
    case T_vkCreateImageView: {
        const VkImageViewCreateInfo *v = P(VkImageViewCreateInfo, a[1]);
        uint64_t *e = entry(handle(a[3]));
        e[0] = H(v->image), e[1] = v->subresourceRange.baseArrayLayer, e[2] = v->subresourceRange.baseMipLevel;
        fprintf(g_out, "view " X " " X " format %d aspect %x mip %u+%u layer %u+%u\n", H(handle(a[3])), H(v->image), v->format, v->subresourceRange.aspectMask,
                v->subresourceRange.baseMipLevel, v->subresourceRange.levelCount, v->subresourceRange.baseArrayLayer, v->subresourceRange.layerCount);
        break;
    }
    case T_vkCreateFramebuffer: {
        const VkFramebufferCreateInfo *f = P(VkFramebufferCreateInfo, a[1]);
        for (uint32_t i = 0; i < 8; i++) entry(handle(a[3]))[i] = i < f->attachmentCount ? H(f->pAttachments[i]) : 0;
        fprintf(g_out, "framebuffer " X " %ux%u", H(handle(a[3])), f->width, f->height);
        for (uint32_t i = 0; i < f->attachmentCount && !(f->flags & VK_FRAMEBUFFER_CREATE_IMAGELESS_BIT); i++) fprintf(g_out, " " X, H(f->pAttachments[i]));
        fputc('\n', g_out);
        break;
    }
    case T_vkCreateRenderPass: {
        const VkRenderPassCreateInfo *r = P(VkRenderPassCreateInfo, a[1]);
        fprintf(g_out, "renderpass " X, H(handle(a[3])));
        for (uint32_t i = 0; i < r->attachmentCount; i++) {
            const VkAttachmentDescription *t = &r->pAttachments[i];
            fprintf(g_out, " %d:%d:%d:%d:%d", t->format, t->loadOp, t->storeOp, t->initialLayout, t->finalLayout);
        }
        fputc('\n', g_out);
        break;
    }
    case T_vkCreateBuffer: entry(handle(a[3]))[4] = P(VkBufferCreateInfo, a[1])->size; break;
    case T_vkMapMemory: entry(H(a[1]))[5] = handle(a[5]) - a[2]; break;
    case T_vkBindBufferMemory: entry(H(a[1]))[6] = H(a[2]), entry(H(a[1]))[7] = H(a[3]); break;
    case T_vkBindBufferMemory2: case T_vkBindBufferMemory2KHR:
        for (uint32_t i = 0; i < (uint32_t)a[1]; i++) {
            const VkBindBufferMemoryInfo *b = P(VkBindBufferMemoryInfo, a[2]) + i;
            entry(H(b->buffer))[6] = H(b->memory), entry(H(b->buffer))[7] = b->memoryOffset;
        }
        break;
    case T_vkAllocateDescriptorSets:
        for (uint32_t i = 0; i < P(VkDescriptorSetAllocateInfo, a[1])->descriptorSetCount; i++) find_set(P(uint64_t, a[2])[i])->n = 0;
        break;
    }
}
static void submitted(uint64_t queue, uint64_t cb) { // the constants of its passes' first draw, as the graphics chip will find them
    fprintf(g_out, "submit " X " " X "\n", H(queue), H(cb));
    const Recording *r = g_save.shadows ? recording(cb) : NULL;
    for (int i = 0; r && i < r->constants_n; i++) {
        const uint64_t *b = entry(r->constants[i].buffer), start = b[6] ? entry(b[6])[5] : 0;
        const uint8_t *p = start ? P(uint8_t, start + b[7] + r->constants[i].at) : NULL;
        uint64_t hash = 14695981039346656037ull;
        for (uint32_t k = 0; p && k < r->constants[i].size; k++) hash = (hash ^ p[k]) * 1099511628211ull;
        const uint64_t *view = entry(entry(r->framebuffer)[0]);
        fprintf(g_out, "constants %d image " X " layer %u width %u set %u binding %u buffer " X "+%llx size %u hash %016llx", g_frames, H(view[0]), (uint32_t)view[1], r->area.extent.width,
                r->constants[i].set, r->constants[i].binding, H(r->constants[i].buffer), (unsigned long long)r->constants[i].at, r->constants[i].size, p ? (unsigned long long)hash : 0ull);
        for (uint32_t k = 0; p && k < r->constants[i].size / 4 && k < 96; k++) fprintf(g_out, " %.7g", (double)P(float, p)[k]);
        fputc('\n', g_out);
    }
}
static void called(int id, const uint64_t *a) {
    switch (id) {
    case T_vkDestroyShaderModule: {
        uint64_t *m = entry(H(a[1]));
        free((void *)m[0]);
        m[0] = 0;
        return;
    }
    case T_vkDestroyImage: fprintf(g_out, "destroy " X "\n", H(a[1])); return;
    case T_vkUpdateDescriptorSetWithTemplate: fprintf(g_out, "template " X "\n", H(a[1])); return;
    case T_vkUpdateDescriptorSets:
        for (uint32_t i = 0; i < (uint32_t)a[1]; i++) {
            const VkWriteDescriptorSet *w = P(VkWriteDescriptorSet, a[2]) + i;
            for (uint32_t j = 0; holds_image(w->descriptorType) && j < w->descriptorCount; j++)
                put(H(w->dstSet), w->dstBinding, w->dstArrayElement + j, w->descriptorType, &w->pImageInfo[j]);
            for (uint32_t j = 0; holds_constants(w->descriptorType) && j < w->descriptorCount; j++) {
                const VkDescriptorBufferInfo *b = &w->pBufferInfo[j];
                put(H(w->dstSet), w->dstBinding, w->dstArrayElement + j, w->descriptorType,
                    &(VkDescriptorImageInfo){(VkSampler)b->offset, (VkImageView)b->buffer, (VkImageLayout)(b->range > 65536 ? 65536 : b->range)});
            }
        }
        for (uint32_t i = 0; i < (uint32_t)a[3]; i++) {
            const VkCopyDescriptorSet *w = P(VkCopyDescriptorSet, a[4]) + i;
            const Set from = *find_set(H(w->srcSet));
            for (uint32_t j = 0; j < from.n; j++) {
                uint32_t e = from.slot[j].element - w->srcArrayElement;
                if (from.slot[j].binding == w->srcBinding && e < w->descriptorCount)
                    put(H(w->dstSet), w->dstBinding, w->dstArrayElement + e, from.slot[j].type, &from.slot[j].image);
            }
        }
        return;
    }
    if (!g_frames) return;
    switch (id) {
    case T_vkQueueSubmit:
        for (uint32_t i = 0; i < (uint32_t)a[1]; i++)
            for (uint32_t j = 0; j < P(VkSubmitInfo, a[2])[i].commandBufferCount; j++)
                submitted(a[0], H(P(VkSubmitInfo, a[2])[i].pCommandBuffers[j]));
        break;
    case T_vkQueueSubmit2KHR:
        for (uint32_t i = 0; i < (uint32_t)a[1]; i++)
            for (uint32_t j = 0; j < P(VkSubmitInfo2, a[2])[i].commandBufferInfoCount; j++)
                submitted(a[0], H(P(VkSubmitInfo2, a[2])[i].pCommandBufferInfos[j].commandBuffer));
        break;
    case T_vkBeginCommandBuffer: fprintf(g_out, "cb " X " begin\n", H(a[0])); break;
    case T_vkCmdExecuteCommands:
        for (uint32_t i = 0; i < (uint32_t)a[1]; i++) fprintf(g_out, "cb " X " execute " X "\n", H(a[0]), H(P(uint64_t, a[2])[i]));
        break;
    case T_vkCmdBeginRenderPass:
        fprintf(g_out, "cb " X " pass " X " " X "\n", H(a[0]), H(P(VkRenderPassBeginInfo, a[1])->renderPass), H(P(VkRenderPassBeginInfo, a[1])->framebuffer));
        break;
    case T_vkCmdEndRenderPass: fprintf(g_out, "cb " X " endpass\n", H(a[0])); break;
    case T_vkCmdBindPipeline: fprintf(g_out, "cb " X " pipeline %d " X "\n", H(a[0]), (int)a[1], H(a[2])); break;
    case T_vkCmdBindDescriptorSets:
        for (uint32_t i = 0; i < (uint32_t)a[4]; i++) {
            const Set *s = find_set(P(uint64_t, a[5])[i]);
            fprintf(g_out, "cb " X " set %d %u", H(a[0]), (int)a[1], (uint32_t)a[3] + i);
            for (uint32_t j = 0; j < s->n && j < 64; j++)
                fprintf(g_out, " %u.%u:%u:" X ":%d", s->slot[j].binding, s->slot[j].element, s->slot[j].type, H(s->slot[j].image.imageView), s->slot[j].image.imageLayout);
            fputc('\n', g_out);
        }
        break;
    case T_vkCmdPipelineBarrier:
        for (uint32_t i = 0; i < (uint32_t)a[8]; i++) {
            const VkImageMemoryBarrier *b = P(VkImageMemoryBarrier, a[9]) + i;
            image_barrier(a[0], H(b->image), b->oldLayout, b->newLayout, b->srcAccessMask, b->dstAccessMask, (uint32_t)a[1], (uint32_t)a[2]);
        }
        break;
    case T_vkCmdPipelineBarrier2KHR: case T_vkCmdSetEvent2KHR: case T_vkCmdWaitEvents2KHR: {
        if (id != T_vkCmdPipelineBarrier2KHR) fprintf(g_out, "cb " X " %s\n", H(a[0]), g_name[id]);
        const VkDependencyInfo *d = P(VkDependencyInfo, a[id == T_vkCmdPipelineBarrier2KHR ? 1 : id == T_vkCmdSetEvent2KHR ? 2 : 3]);
        for (uint32_t i = 0; i < d->imageMemoryBarrierCount; i++) {
            const VkImageMemoryBarrier2 *b = &d->pImageMemoryBarriers[i];
            image_barrier(a[0], H(b->image), b->oldLayout, b->newLayout, b->srcAccessMask, b->dstAccessMask, b->srcStageMask, b->dstStageMask);
        }
        break;
    }
    case T_vkCmdCopyImage: case T_vkCmdBlitImage: case T_vkCmdResolveImage:
        fprintf(g_out, "cb " X " %s " X " > " X "\n", H(a[0]), g_name[id], H(a[1]), H(a[3]));
        break;
    case T_vkCmdCopyBufferToImage: fprintf(g_out, "cb " X " %s > " X "\n", H(a[0]), g_name[id], H(a[2])); break;
    case T_vkCmdClearColorImage: case T_vkCmdClearDepthStencilImage: case T_vkCmdCopyImageToBuffer:
        fprintf(g_out, "cb " X " %s " X "\n", H(a[0]), g_name[id], H(a[1]));
        break;
    case T_vkCmdBindIndexBuffer: index_bind(a[0], H(a[1]), H(a[2]), (uint32_t)a[3]); break;
    case T_vkCmdBindVertexBuffers: vertex_bind(a[0], (uint32_t)a[1], (uint32_t)a[2], P(uint64_t, a[3]), P(uint64_t, a[4])); break;
    case T_vkCmdDrawIndexed: {
        vertex_draw(a[0]);
        const int range = index_draw(a[0], (uint32_t)a[1], (uint32_t)a[3]);
        fprintf(g_out, "cb " X " %s %u %u %u %d %u range %d\n", H(a[0]), g_name[id], (uint32_t)a[1], (uint32_t)a[2], (uint32_t)a[3], (int)a[4], (uint32_t)a[5], range);
        break;
    }
    default: // draws and dispatches
        fprintf(g_out, "cb " X " %s %u %u %u\n", H(a[0]), g_name[id], (uint32_t)a[1], (uint32_t)a[2], (uint32_t)a[3]);
    }
}
void vk_trace_present(void) {
    if (!g_out) return;
    pthread_mutex_lock(&g_lock);
    if (g_frames) {
        fputs(--g_frames ? "present\n" : "end\n", g_out);
        if (!g_frames && g_save.on) write_saved();
        if (!g_frames && g_idx.f) fclose(g_idx.f), g_idx.f = NULL;
        if (!g_frames && g_idx.vertices) fclose(g_idx.vertices), g_idx.vertices = NULL;
    } else if (!access(g_go, F_OK)) {
        FILE *f = fopen(g_go, "r");
        char what[16] = "";
        if (f && !fgets(what, sizeof what, f)) what[0] = 0;
        const int indices = !strncmp(what, "indices", 7);
        g_save.on = what[0] && !indices && g_save.dev;
        g_save.shadows = !strncmp(what, "shadows", 7);
        if (indices) {
            char path[1100];
            snprintf(path, sizeof path, "%.*s.idx", (int)strlen(g_go) - 3, g_go);
            g_idx.f = fopen(path, "wb"), g_idx.n = 0;
            snprintf(path, sizeof path, "%.*s.vtx", (int)strlen(g_go) - 3, g_go);
            g_idx.vertices = fopen(path, "wb"), g_idx.buffers = 0;
            memset(g_bound, 0, sizeof g_bound);
        }
        g_save.n = 0, g_save.used = 0;
        memset(g_recording, 0, sizeof g_recording);
        if (f) fclose(f);
        remove(g_go);
        g_frames = g_save.shadows ? 6 : 3;
        fputs("start\n", g_out);
    }
    fflush(g_out);
    pthread_mutex_unlock(&g_lock);
}
static void save_written(int id, const uint64_t *a) {
    Recording *r = recording(a[0]);
    if (id == T_vkCmdBeginRenderPass) r->framebuffer = H(P(VkRenderPassBeginInfo, a[1])->framebuffer), r->area = P(VkRenderPassBeginInfo, a[1])->renderArea;
    if (g_save.shadows) {
        if (id == T_vkCmdBeginRenderPass) r->constants_n = 0, r->counted = 0;
        if (id == T_vkCmdEndRenderPass && r->framebuffer) save_depth(r);
        if (id == T_vkCmdBindDescriptorSets && a[1] == 0) {
            uint32_t next = 0;
            const uint32_t n = (uint32_t)a[6], *offset = P(uint32_t, a[7]);
            for (uint32_t i = 0; i < (uint32_t)a[4]; i++) {
                const uint32_t set = ((uint32_t)a[3] + i) & 7;
                const Set *s = find_set(r->sets[set] = P(uint64_t, a[5])[i]);
                uint32_t dynamic = 0;
                for (uint32_t j = 0; j < s->n; j++) dynamic += s->slot[j].type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
                for (uint32_t j = 0; j < dynamic && j < 8 && next + j < n; j++) r->dynamic[set][j] = offset[next + j];
                next += dynamic;
            }
        }
        if (id == T_vkCmdDrawIndexed && r->framebuffer && !r->counted++)
            for (uint32_t i = 0; i < 8; i++) {
                const Set *s = r->sets[i] ? find_set(r->sets[i]) : NULL;
                for (uint32_t j = 0; s && j < s->n && r->constants_n < 16; j++) {
                    if (!holds_constants(s->slot[j].type)) continue;
                    uint32_t before = 0; // offsets come in the order of the bindings
                    for (uint32_t k = 0; k < s->n; k++)
                        before += s->slot[k].type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC && s->slot[k].binding < s->slot[j].binding;
                    const uint64_t more = s->slot[j].type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC && before < 8 ? r->dynamic[i][before] : 0;
                    r->constants[r->constants_n].set = i, r->constants[r->constants_n].binding = s->slot[j].binding;
                    r->constants[r->constants_n].size = (uint32_t)s->slot[j].image.imageLayout, r->constants[r->constants_n].buffer = H(s->slot[j].image.imageView);
                    r->constants[r->constants_n++].at = H(s->slot[j].image.sampler) + more;
                }
            }
        return;
    }
    if (id == T_vkCmdBindDescriptorSets && a[1] == 1)
        for (uint32_t i = 0; i < (uint32_t)a[4]; i++) r->sets[((uint32_t)a[3] + i) & 7] = P(uint64_t, a[5])[i];
    if (id == T_vkCmdEndRenderPass && r->framebuffer)
        for (int i = 0; i < 8; i++)
            if (entry(r->framebuffer)[i]) save_image(a[0], *entry(entry(r->framebuffer)[i]));
    if (id == T_vkCmdBindDescriptorSets && a[1] == 0)
        for (uint32_t i = 0; i < (uint32_t)a[4]; i++) r->drawn[((uint32_t)a[3] + i) & 7] = P(uint64_t, a[5])[i];
    if (id == T_vkCmdEndRenderPass) // volumes the pass read, to see whether they still hold what was written
        for (int i = 0; i < 8; i++) {
            const Set *s = r->drawn[i] ? find_set(r->drawn[i]) : NULL;
            for (uint32_t j = 0; s && j < s->n; j++) {
                const uint64_t view = H(s->slot[j].image.imageView), image = holds_image(s->slot[j].type) && view ? *entry(view) : 0;
                if (image && entry(image)[3] > 1) save_image(a[0], image);
            }
        }
    if (id == T_vkCmdDispatch || id == T_vkCmdDispatchIndirect)
        for (int i = 0; i < 8; i++) {
            const Set *s = r->sets[i] ? find_set(r->sets[i]) : NULL;
            for (uint32_t j = 0; s && j < s->n; j++)
                if (s->slot[j].type == 3 && s->slot[j].image.imageView) save_image(a[0], *entry(H(s->slot[j].image.imageView)));
        }
}
static int32_t traced(SeCpu *c, void *ctx) {
    const Traced *t = ctx;
    uint64_t a[10] = {SYSV_ARG0(c), SYSV_ARG1(c), SYSV_ARG2(c), SYSV_ARG3(c), SYSV_ARG4(c), SYSV_ARG5(c),
                      sysv_stack_arg(c, 0), sysv_stack_arg(c, 1), sysv_stack_arg(c, 2), sysv_stack_arg(c, 3)};
    pthread_mutex_lock(&g_lock);
    called(t->id, a);
    pthread_mutex_unlock(&g_lock);
    uint64_t r = t->fn(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9]);
    if (g_save.on && (g_frames == 2 || (g_save.shadows && g_frames)) && t->id >= T_vkCmdExecuteCommands) {
        pthread_mutex_lock(&g_lock);
        save_written(t->id, a);
        pthread_mutex_unlock(&g_lock);
    }
    if (t->id <= T_vkAllocateDescriptorSets && t->id != T_vkDestroyImage && t->id != T_vkDestroyShaderModule && (int32_t)r == 0) {
        pthread_mutex_lock(&g_lock);
        made(t->id, a);
        pthread_mutex_unlock(&g_lock);
    }
    return sysv_ret(c, r);
}

uint64_t vk_trace_wrap(const char *name, const char *trampoline, void *fn) {
    static int on = -1;
    if (on < 0) {
        const char *path = getenv("BG3_VK_TRACE");
        on = path && (g_out = fopen(path, "w")) && (g_sets = calloc(SETS, sizeof *g_sets)) && (g_entry = calloc(ENTRIES, sizeof *g_entry));
        if (on) snprintf(g_go, sizeof g_go, "%s.go", path);
    }
    for (int i = 0; on && fn && i < COUNT; i++)
        if (!strcmp(name, g_name[i])) {
            Traced *t = malloc(sizeof *t);
            *t = (Traced){i, (Fn10)fn};
            return bg3_register_trampoline_ctx(trampoline, traced, t);
        }
    return 0;
}
