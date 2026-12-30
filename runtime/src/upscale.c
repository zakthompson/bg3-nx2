// Another upscaler in place of the game's FSR 2. The game's is seven compute shaders, one after the other. This recognizes them by their words, keeps
// what is bound for them, leaves out all but the first (it makes the masks for things that can be seen through), and in place of the last hands the
// same images and the camera to the other upscaler, which writes to the same output. If that can't run, the game's own does, from the next frame on.
//
//   BG3_UPSCALE=asr      Arm's Accuracy Super Resolution (upscale_asr.cpp), if it was built in
//              =fsr3     the upscaler of AMD's FSR 3.1 (upscale_fsr3.cpp), the same
//   BG3_UPSCALE_SHARP=<0 to 100>  sharpens at least so much. The game asks for 0, the weakest there is; FSR 3.1 is softer than its FSR 2 then, with 50
//                        about the same, so that is what it gets by itself
//   BG3_UPSCALE_SEE=1    writes to the log what the steps get, for three of the pictures that are played: image, format, size and constants;
//                        and with turns (BG3_AB=upscale:<s>) when they change
#include "upscale.h"
#include "vk_ab.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { STEPS = 7, SLOTS = 16, SETS = 1024, MAP = 1 << 17 };
static const struct { uint32_t words; uint64_t is; const char *name; } g_step[STEPS] = { // is: of all words, as in shader(); others are as long
    {2520, 0x79ac693e5226d9ea, "reactive"}, {10711, 0x32dcd48e4d59c923, "luminance pyramid"}, {1992, 0xa2aaeeab3c539600, "depth before"}, {4003, 0xba00f630528b2127, "depth clip"},
    {1328, 0x7babad433f16e7f4, "lock"}, {8156, 0x56c08b93adbaf2b2, "accumulate"}, {5605, 0x0e3a02c854ff0b5e, "sharpen"}};
extern volatile uint64_t bg3_world_frames, bg3_played_from;

// Everything by its handle; the kind keeps a view and an image with the same number apart.
enum { KEEP = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT };
enum { MODULE, VIEW, IMAGE, BUFFER, MEMORY, SET, LAYOUT, SETS_OF, KINDS };
typedef struct { uint64_t key, a, b; uint32_t c, d, e; } Entry;
static Entry *g_map;
static uint32_t g_used;
static uint8_t g_sets_seen[1 << 16]; // whether a set with this number may be one of g_set, to be asked without the lock
#define SEEN(set) g_sets_seen[((uint64_t)(set) * 0x9e3779b97f4a7c15ull) >> 48]
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static Entry *entry(int kind, uint64_t handle, int make) { // under the lock
    const uint64_t key = handle * KINDS + (uint64_t)kind + 1;
    if (!g_map && !(g_map = calloc(MAP, sizeof *g_map))) abort();
    size_t i = (size_t)((key * 0x9e3779b97f4a7c15ull) >> 47) % MAP;
    for (size_t n = 0; n < MAP; n++, i = (i + 1) % MAP) {
        if (g_map[i].key == key) return &g_map[i];
        if (!g_map[i].key) {
            if (!make || g_used > MAP / 2) return NULL;
            if (++g_used >= 4096 && !(g_used & (g_used - 1))) fprintf(stderr, "[upscale] %u things kept%s\n", g_used, g_used == MAP / 2 ? ": no room for more" : "");
            g_map[i].key = key;
            return &g_map[i];
        }
    }
    return NULL;
}
static void put(int kind, uint64_t handle, Entry with) {
    pthread_mutex_lock(&g_lock);
    Entry *e = entry(kind, handle, 1);
    if (e) with.key = e->key, *e = with;
    pthread_mutex_unlock(&g_lock);
}
// Another thing had this number before. Without this it would be taken for that
static void forget(int kind, uint64_t handle) {
    pthread_mutex_lock(&g_lock);
    Entry *e = entry(kind, handle, 0);
    if (e) e->a = e->b = 0, e->c = e->d = e->e = 0;
    pthread_mutex_unlock(&g_lock);
}
static int get(int kind, uint64_t handle, Entry *out) {
    pthread_mutex_lock(&g_lock);
    const Entry *e = entry(kind, handle, 0);
    if (e) *out = *e;
    pthread_mutex_unlock(&g_lock);
    return e != NULL;
}
typedef struct { uint8_t there; VkDescriptorType type; uint64_t what, at, size; VkImageLayout layout; } Slot;
typedef struct { uint64_t set; Slot slot[SLOTS]; } Set;
static Set g_set[SETS]; // those with a layout that a step of FSR 2 has; the game writes them once and keeps them
static uint32_t g_next;
static Set *set_of(uint64_t set, int make) { // under the lock; make: it was allocated just now
    Entry *e = entry(SET, set, make);
    if (!e) return NULL;
    if (e->c && g_set[e->c - 1].set == set) return &g_set[e->c - 1];
    if (!make) return NULL;
    Set *s = &g_set[g_next % SETS];
    e->c = g_next++ % SETS + 1;
    memset(s, 0, sizeof *s), s->set = set;
    __atomic_store_n(&SEEN(set), 1, __ATOMIC_RELAXED);
    return s;
}

static uint64_t g_step_is[STEPS]; // their pipelines
static PFN_vkCreateShaderModule g_shader;
static PFN_vkCreateComputePipelines g_pipelines;
static PFN_vkCreateImageView g_view;
static PFN_vkCreateImage g_image;
static PFN_vkBindBufferMemory g_buffer;
static PFN_vkBindBufferMemory2 g_buffer2;
static PFN_vkMapMemory g_mapped;
static PFN_vkUpdateDescriptorSets g_update;
static PFN_vkCmdBindPipeline g_bind;
static PFN_vkCmdBindDescriptorSets g_sets;
static PFN_vkCmdDispatch g_dispatch;
static PFN_vkCreatePipelineLayout g_layout;
static PFN_vkAllocateDescriptorSets g_allocate;
static PFN_vkCmdPipelineBarrier g_barrier;
static PFN_vkCmdPipelineBarrier2 g_barrier2;
static uint64_t g_watch[4]; // picture, motion, depth and the masks' first, from "depth before" to "sharpen"
static _Thread_local struct { VkCommandBuffer cb; int step; uint64_t set[4]; uint32_t offsets_n, offsets[8]; } t; // what this thread is recording

static int wanted(void) {
    static int is = -1;
    if (is < 0) {
        const char *e = getenv("BG3_UPSCALE");
        is = 0;
#ifdef BG3_ASR
        if (e && !strcmp(e, "asr")) is = 1;
#endif
#ifdef BG3_FSR3
        if (e && !strcmp(e, "fsr3")) is = 2;
#endif
        if (e && *e && !is) fprintf(stderr, "[upscale] there is no \"%s\"\n", e);
    }
    return is;
}
static VKAPI_ATTR VkResult VKAPI_CALL shader(VkDevice dev, const VkShaderModuleCreateInfo *in, const VkAllocationCallbacks *a, VkShaderModule *out) {
    const VkResult r = g_shader(dev, in, a, out);
    const uint32_t n = (uint32_t)(in->codeSize / 4);
    int step = 0;
    if (r) return r;
    for (int i = 0; i < STEPS && !step; i++) {
        if (g_step[i].words != n) continue;
        uint64_t h = 14695981039346656037ull;
        for (uint32_t k = 0; k < n; k++) h = (h ^ in->pCode[k]) * 1099511628211ull;
        if (h == g_step[i].is) step = i + 1, fprintf(stderr, "[upscale] found \"%s\"\n", g_step[i].name);
    }
    if (step) put(MODULE, (uint64_t)*out, (Entry){.c = (uint32_t)step});
    else forget(MODULE, (uint64_t)*out);
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL pipelines(VkDevice dev, VkPipelineCache cache, uint32_t n, const VkComputePipelineCreateInfo *in, const VkAllocationCallbacks *a, VkPipeline *out) {
    const VkResult r = g_pipelines(dev, cache, n, in, a, out);
    for (uint32_t i = 0; i < n && !r; i++) {
        Entry e = {0};
        get(MODULE, (uint64_t)in[i].stage.module, &e);
        if (e.c && in[i].stage.pSpecializationInfo) fprintf(stderr, "[upscale] \"%s\" has %u constants of its own\n", g_step[e.c - 1].name, in[i].stage.pSpecializationInfo->mapEntryCount);
        if (e.c) __atomic_store_n(&g_step_is[e.c - 1], (uint64_t)out[i], __ATOMIC_RELAXED);
        Entry l;
        if (e.c && get(LAYOUT, (uint64_t)in[i].layout, &l)) for (int k = 0; k < 2; k++) {
            const uint64_t one = k ? l.b : l.a;
            if (one) put(SETS_OF, one, (Entry){.c = 1});
        }
    }
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL layout(VkDevice dev, const VkPipelineLayoutCreateInfo *in, const VkAllocationCallbacks *a, VkPipelineLayout *out) {
    const VkResult r = g_layout(dev, in, a, out);
    if (!r) put(LAYOUT, (uint64_t)*out, (Entry){.a = in->setLayoutCount > 0 ? (uint64_t)in->pSetLayouts[0] : 0, .b = in->setLayoutCount > 1 ? (uint64_t)in->pSetLayouts[1] : 0});
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL allocate(VkDevice dev, const VkDescriptorSetAllocateInfo *in, VkDescriptorSet *out) {
    const VkResult r = g_allocate(dev, in, out);
    for (uint32_t i = 0; i < in->descriptorSetCount && !r; i++) {
        Entry e;
        if (!get(SETS_OF, (uint64_t)in->pSetLayouts[i], &e)) continue;
        pthread_mutex_lock(&g_lock), set_of((uint64_t)out[i], 1), pthread_mutex_unlock(&g_lock);
    }
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL image(VkDevice dev, const VkImageCreateInfo *in, const VkAllocationCallbacks *a, VkImage *out) {
    VkImageCreateInfo with = *in;
    // FSR 2 computes its output, others draw it
    if (wanted() && in->format == VK_FORMAT_B10G11R11_UFLOAT_PACK32 && in->usage & VK_IMAGE_USAGE_STORAGE_BIT) with.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    const VkResult r = g_image(dev, &with, a, out);
    if (!r && !(in->usage & KEEP)) forget(IMAGE, (uint64_t)*out);
    else if (!r) put(IMAGE, (uint64_t)*out, (Entry){.a = in->usage, .b = in->mipLevels, .c = (uint32_t)in->format, .d = in->extent.width, .e = in->extent.height});
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL view(VkDevice dev, const VkImageViewCreateInfo *in, const VkAllocationCallbacks *a, VkImageView *out) {
    const VkResult r = g_view(dev, in, a, out);
    Entry of;
    if (!r && !(get(IMAGE, (uint64_t)in->image, &of) && of.a)) forget(VIEW, (uint64_t)*out);
    else if (!r) put(VIEW, (uint64_t)*out, (Entry){.a = (uint64_t)in->image, .b = in->subresourceRange.aspectMask, .c = (uint32_t)in->format, .d = in->subresourceRange.baseMipLevel, .e = in->subresourceRange.levelCount});
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL buffer(VkDevice dev, VkBuffer b, VkDeviceMemory m, VkDeviceSize at) {
    put(BUFFER, (uint64_t)b, (Entry){.a = (uint64_t)m, .b = at});
    return g_buffer(dev, b, m, at);
}
static VKAPI_ATTR VkResult VKAPI_CALL buffer2(VkDevice dev, uint32_t n, const VkBindBufferMemoryInfo *in) {
    for (uint32_t i = 0; i < n; i++) put(BUFFER, (uint64_t)in[i].buffer, (Entry){.a = (uint64_t)in[i].memory, .b = in[i].memoryOffset});
    return g_buffer2(dev, n, in);
}
static VKAPI_ATTR VkResult VKAPI_CALL mapped(VkDevice dev, VkDeviceMemory m, VkDeviceSize at, VkDeviceSize size, VkMemoryMapFlags flags, void **out) {
    const VkResult r = g_mapped(dev, m, at, size, flags, out);
    if (!r) put(MEMORY, (uint64_t)m, (Entry){.a = (uint64_t)(uintptr_t)*out - at});
    return r;
}
static VKAPI_ATTR void VKAPI_CALL update(VkDevice dev, uint32_t n, const VkWriteDescriptorSet *w, uint32_t copies, const VkCopyDescriptorSet *c) {
    int any = 0;
    for (uint32_t i = 0; i < n && !any; i++) any = __atomic_load_n(&SEEN(w[i].dstSet), __ATOMIC_RELAXED);
    if (!any) {
        g_update(dev, n, w, copies, c);
        return;
    }
    pthread_mutex_lock(&g_lock);
    for (uint32_t i = 0; i < n; i++) {
        Set *s = w[i].dstBinding < SLOTS ? set_of((uint64_t)w[i].dstSet, 0) : NULL;
        for (uint32_t k = 0; s && k < w[i].descriptorCount && w[i].dstBinding + k < SLOTS; k++) {
            Slot *to = &s->slot[w[i].dstBinding + k];
            *to = (Slot){.there = 1, .type = w[i].descriptorType};
            if (w[i].pImageInfo && w[i].descriptorType <= VK_DESCRIPTOR_TYPE_STORAGE_IMAGE) to->what = (uint64_t)w[i].pImageInfo[k].imageView, to->layout = w[i].pImageInfo[k].imageLayout;
            else if (w[i].pBufferInfo) to->what = (uint64_t)w[i].pBufferInfo[k].buffer, to->at = w[i].pBufferInfo[k].offset, to->size = w[i].pBufferInfo[k].range;
        }
    }
    pthread_mutex_unlock(&g_lock);
    g_update(dev, n, w, copies, c);
}
static void now(VkCommandBuffer cb) { if (t.cb != cb) memset(&t, 0, sizeof t), t.cb = cb; }
static VKAPI_ATTR void VKAPI_CALL bind(VkCommandBuffer cb, VkPipelineBindPoint point, VkPipeline p) {
    if (point == VK_PIPELINE_BIND_POINT_COMPUTE) {
        now(cb), t.step = 0;
        for (int i = 0; i < STEPS; i++) if (__atomic_load_n(&g_step_is[i], __ATOMIC_RELAXED) == (uint64_t)p) t.step = i + 1;
    }
    g_bind(cb, point, p);
}
static VKAPI_ATTR void VKAPI_CALL sets(VkCommandBuffer cb, VkPipelineBindPoint point, VkPipelineLayout layout, uint32_t first, uint32_t n, const VkDescriptorSet *s, uint32_t offsets_n, const uint32_t *offsets) {
    if (point == VK_PIPELINE_BIND_POINT_COMPUTE) {
        now(cb);
        for (uint32_t i = 0; i < n && first + i < 4; i++) t.set[first + i] = (uint64_t)s[i];
        t.offsets_n = offsets_n < 8 ? offsets_n : 8;
        if (offsets_n) memcpy(t.offsets, offsets, t.offsets_n * 4);
    }
    g_sets(cb, point, layout, first, n, s, offsets_n, offsets);
}
static void constants(const Slot *s, uint32_t moved) {
    Entry b, m;
    if (!get(BUFFER, s->what, &b) || !get(MEMORY, b.a, &m)) { fprintf(stderr, " (not visible)\n"); return; }
    const uint32_t *w = (const uint32_t *)(uintptr_t)(m.a + b.b + s->at + moved);
    fprintf(stderr, " at +%llu+%u:", (unsigned long long)s->at, moved);
    const uint32_t n = s->size == VK_WHOLE_SIZE || s->size > 160 ? 40 : (uint32_t)s->size / 4;
    for (uint32_t i = 0; i < n; i++) {
        float f;
        memcpy(&f, &w[i], 4);
        if (w[i] < 100000 || w[i] > 0xffff0000u) fprintf(stderr, " %d", (int)w[i]);
        else fprintf(stderr, " %g", f);
    }
    fprintf(stderr, "\n");
}
static void tell(uint32_t x, uint32_t y, uint32_t z) {
    fprintf(stderr, "[upscale] \"%s\", %u x %u x %u groups, %u offsets", g_step[t.step - 1].name, x, y, z, t.offsets_n);
    for (uint32_t i = 0; i < t.offsets_n; i++) fprintf(stderr, " %u", t.offsets[i]);
    fprintf(stderr, "\n");
    for (int k = 0; k < 4; k++) {
        Set s = {0};
        pthread_mutex_lock(&g_lock);
        const Set *of = t.set[k] ? set_of(t.set[k], 0) : NULL;
        if (of) s = *of;
        pthread_mutex_unlock(&g_lock);
        uint32_t dynamic = 0;
        for (int i = 0; i < SLOTS; i++) {
            const Slot *o = &s.slot[i];
            if (!o->there) continue;
            fprintf(stderr, "[upscale]   %d.%d type %d", k, i, (int)o->type);
            Entry v, im;
            if (o->type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER || o->type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) {
                const uint32_t moved = o->type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC && dynamic < t.offsets_n ? t.offsets[dynamic++] : 0;
                constants(o, moved);
            } else if (get(VIEW, o->what, &v) && get(IMAGE, v.a, &im))
                fprintf(stderr, " image %llx: %ux%u format %u (seen as %u), mip %u+%u of %llu, aspect %llu, usage 0x%llx, layout %d\n", (unsigned long long)v.a, im.d, im.e, im.c, v.c, v.d, v.e, (unsigned long long)im.b, (unsigned long long)v.b,
                        (unsigned long long)im.a, (int)o->layout);
            else fprintf(stderr, " %llx\n", (unsigned long long)o->what);
        }
    }
}
// What all steps share: Fsr2Constants of FSR 2.2 with two pairs of the game's own, which are 0, probably where the picture begins
typedef struct {
    int32_t from[2], size[2], most[2], to_from[2], to[2], colour[2], mip_size[2], mip, frame;
    float depth[4], jitter[2], motion[2], down[2], cancel[2], exposure, exposure_before, tan_half, phases, seconds, change, meters;
} Constants;
static struct { VkPhysicalDevice phys; VkDevice dev; PFN_vkGetDeviceProcAddr of; } g_dev;
static int g_failed, g_off; // since when not a frame was made by the other; in turns with the game's
static _Thread_local Bg3Frame g_frame; // the steps of a frame are recorded by one thread
int bg3_upscale_wanted(void) { return wanted() > 0; }
static Bg3Picture picture(const Set *s, int slot) {
    Entry v, im;
    if (!s->slot[slot].there || !get(VIEW, s->slot[slot].what, &v) || !get(IMAGE, v.a, &im)) return (Bg3Picture){0};
    return (Bg3Picture){(VkImage)v.a, (VkFormat)im.c, im.d, im.e};
}
static const void *shared(const Set *s, int slot, uint32_t moved) {
    Entry b, m;
    if (!s->slot[slot].there || !get(BUFFER, s->slot[slot].what, &b) || !get(MEMORY, b.a, &m)) return NULL;
    return (const void *)(uintptr_t)(m.a + b.b + s->slot[slot].at + moved);
}
// The game has made the depth ready for drawing again before the last step; the other images are as they were for the steps
static void depth_state(VkCommandBuffer cb, int read) {
    const VkImageLayout draw = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, look = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    const VkPipelineStageFlags drawn = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, looked = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    const VkAccessFlags draws = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = read ? draws : VK_ACCESS_SHADER_READ_BIT, .dstAccessMask = read ? VK_ACCESS_SHADER_READ_BIT : draws,
                                    .oldLayout = read ? draw : look, .newLayout = read ? look : draw, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                    .image = g_frame.depth.image, .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT | (g_frame.depth.format == VK_FORMAT_D32_SFLOAT ? 0 : VK_IMAGE_ASPECT_STENCIL_BIT), 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS}};
    g_barrier(cb, read ? drawn : looked, read ? looked : drawn, 0, 0, NULL, 0, NULL, 1, &b);
}
// One step, instead of the game's. Whether it is dealt with and the game's must not run
static int instead(VkCommandBuffer cb) {
    Set s;
    static int gap; // frames of the game's own between: what is remembered of the ones before is too old
    if (__atomic_load_n(&g_failed, __ATOMIC_RELAXED)) return 0;
    if (t.step == 1) { // the masks, which the others need too, so the game's runs; and the first step of a frame
        const int off = __atomic_load_n(&g_off, __ATOMIC_RELAXED);
        memset(&g_frame, 0, sizeof g_frame), g_frame.cb = off ? NULL : cb;
        gap |= off;
        return 0;
    }
    if (g_frame.cb != cb) return 0;
    if (t.step != 3 && t.step != 4 && t.step != 7) return 1;
    pthread_mutex_lock(&g_lock);
    const Set *of = t.set[1] ? set_of(t.set[1], 0) : NULL;
    if (of) s = *of;
    pthread_mutex_unlock(&g_lock);
    if (of && t.step == 3) g_frame.colour = picture(&s, 5), g_frame.motion = picture(&s, 6), g_frame.depth = picture(&s, 7);
    if (of && t.step == 4) g_frame.reactive = picture(&s, 6), g_frame.composition = picture(&s, 7);
    if (t.step != 7) return 1;
    const Constants *c = of && t.offsets_n == 2 ? shared(&s, 0, t.offsets[0]) : NULL;
    const float *sharp = c ? shared(&s, 1, t.offsets[1]) : NULL;
    if (c && c->depth[0] < 0) {
        const float far = -c->depth[1] / c->depth[0];
        g_frame.output = picture(&s, 2);
        g_frame.wide = (uint32_t)c->size[0], g_frame.high = (uint32_t)c->size[1], g_frame.to_wide = (uint32_t)c->to[0], g_frame.to_high = (uint32_t)c->to[1];
        for (int i = 0; i < 2; i++) g_frame.jitter[i] = c->jitter[i], g_frame.motion_scale[i] = c->motion[i] * (float)c->size[i];
        g_frame.far = far, g_frame.near = c->depth[1] / (1 - c->depth[0]), g_frame.angle = 2 * atanf(c->depth[3]);
        g_frame.ms = c->seconds * 1000, g_frame.exposure = c->exposure, g_frame.reset = c->frame == 0 || gap;
        g_frame.sharp = sharp && sharp[0] > 0 && sharp[0] <= 1 ? fmaxf(1 + log2f(sharp[0]) / 2, 0) : -1;
        static float least = -1;
        if (least < 0) { const char *e = getenv("BG3_UPSCALE_SHARP"); least = e && atoi(e) >= 0 && atoi(e) <= 100 ? (float)atoi(e) / 100 : wanted() == 2 ? 0.5f : 0; }
        if (least > 0) g_frame.sharp = fmaxf(g_frame.sharp, least);
    }
    static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER;
    int ran = 0;
    pthread_mutex_lock(&one);
    if (g_frame.output.image && g_frame.colour.image && g_frame.depth.image && g_frame.motion.image) {
        depth_state(cb, 1);
#ifdef BG3_ASR
        if (wanted() == 1) ran = bg3_asr_run(&g_frame, g_dev.phys, g_dev.dev, g_dev.of);
#endif
#ifdef BG3_FSR3
        if (wanted() == 2) ran = bg3_fsr3_run(&g_frame, g_dev.phys, g_dev.dev, g_dev.of);
#endif
        depth_state(cb, 0);
    }
    static float low = 1e30f, high; // of the game's exposure, told whenever the range has become twice as large
    if (ran && g_frame.exposure > 0 && (g_frame.exposure < low / 2 || g_frame.exposure > high * 2)) {
        low = fminf(low, g_frame.exposure), high = fmaxf(high, g_frame.exposure);
        fprintf(stderr, "[upscale] exposure %.3g, so far from %.3g to %.3g\n", g_frame.exposure, low, high);
    }
    static uint32_t frames;
    if (ran && !frames++)
        fprintf(stderr, "[upscale] first frame, %u things kept, %ux%u to %ux%u, camera %.3f to %.0f, angle %.3f, motion %.3f %.3f, sharp %.2f\n", g_used, g_frame.wide, g_frame.high, g_frame.to_wide, g_frame.to_high, g_frame.near, g_frame.far, g_frame.angle, g_frame.motion_scale[0], g_frame.motion_scale[1], g_frame.sharp);
    pthread_mutex_unlock(&one);
    static int bad;
    if (ran) bad = 0, gap = 0;
    else if (c && !(c->depth[0] < 0) && ++bad < 30) { // a frame behind the loading screen, before there is a camera
        if (bad == 1) fprintf(stderr, "[upscale] no camera yet: size %d %d, to %d %d, frame %d, depth %g %g %g %g\n", c->size[0], c->size[1], c->to[0], c->to[1], c->frame, c->depth[0], c->depth[1], c->depth[2], c->depth[3]);
    } else {
        fprintf(stderr, "[upscale] it didn't run: colour %d, depth %d, motion %d, output %d, constants %d. The game's own from now on\n", !!g_frame.colour.image, !!g_frame.depth.image, !!g_frame.motion.image, !!g_frame.output.image, !!c);
        __atomic_store_n(&g_failed, 1, __ATOMIC_RELAXED);
    }
    g_frame.cb = NULL;
    return 1;
}
// What the upscalers' shaders need and the game may not ask for, as far as the chip can do it
void bg3_upscale_features(VkInstance instance, PFN_vkGetInstanceProcAddr of, VkPhysicalDevice phys, VkDeviceCreateInfo *ci) {
    static VkPhysicalDeviceFeatures plain;
    static VkPhysicalDeviceShaderFloat16Int8Features half;
    if (!wanted()) return;
    PFN_vkGetPhysicalDeviceFeatures2 ask = (PFN_vkGetPhysicalDeviceFeatures2)of(instance, "vkGetPhysicalDeviceFeatures2");
    if (!ask) return;
    VkPhysicalDeviceShaderFloat16Int8Features h = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES};
    VkPhysicalDeviceFeatures2 can = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &h};
    ask(phys, &can);
    VkPhysicalDeviceFeatures *to = NULL;
    VkBool32 *to_half = NULL;
    for (VkBaseOutStructure *s = (VkBaseOutStructure *)ci->pNext; s; s = s->pNext) {
        if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2) to = &((VkPhysicalDeviceFeatures2 *)s)->features;
        else if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES) to_half = &((VkPhysicalDeviceVulkan12Features *)s)->shaderFloat16;
        else if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES) to_half = &((VkPhysicalDeviceShaderFloat16Int8Features *)s)->shaderFloat16;
    }
    if (!to) {
        if (ci->pEnabledFeatures) plain = *ci->pEnabledFeatures;
        ci->pEnabledFeatures = to = &plain;
    }
    if (!to_half) half = h, half.pNext = (void *)ci->pNext, half.shaderInt8 = VK_FALSE, half.shaderFloat16 = VK_FALSE, to_half = &half.shaderFloat16, ci->pNext = &half;
    fprintf(stderr, "[upscale] asked for by the game and possible: half precision %u %u, 16 bit numbers %u %u, writing without a format %u %u, more formats %u %u\n", *to_half, h.shaderFloat16, to->shaderInt16,
            can.features.shaderInt16, to->shaderStorageImageWriteWithoutFormat, can.features.shaderStorageImageWriteWithoutFormat, to->shaderStorageImageExtendedFormats, can.features.shaderStorageImageExtendedFormats);
    *to_half |= h.shaderFloat16, to->shaderInt16 |= can.features.shaderInt16;
    to->shaderStorageImageWriteWithoutFormat |= can.features.shaderStorageImageWriteWithoutFormat, to->shaderStorageImageExtendedFormats |= can.features.shaderStorageImageExtendedFormats;
}
void bg3_upscale_device(VkInstance instance, PFN_vkGetInstanceProcAddr of_instance, VkPhysicalDevice phys, VkDevice dev, PFN_vkGetDeviceProcAddr of_device) {
    g_dev.phys = phys, g_dev.dev = dev, g_dev.of = of_device;
    if (!g_barrier) g_barrier = (PFN_vkCmdPipelineBarrier)of_device(dev, "vkCmdPipelineBarrier"); // the game may use the other kind only
#if defined __APPLE__ && (defined BG3_ASR || defined BG3_FSR3) // the upscalers call these by name; there is no library of Vulkan's to link here
    extern void bg3_vulkan_by_name(VkInstance, PFN_vkGetInstanceProcAddr);
    bg3_vulkan_by_name(instance, of_instance);
#else
    (void)instance, (void)of_instance;
#endif
}
static uint64_t image_at(int slot) {
    pthread_mutex_lock(&g_lock);
    const Set *s = t.set[1] ? set_of(t.set[1], 0) : NULL;
    const uint64_t v = s ? s->slot[slot].what : 0;
    pthread_mutex_unlock(&g_lock);
    Entry e;
    return v && get(VIEW, v, &e) ? e.a : 0;
}
static void change(uint64_t im, VkImageLayout from, VkImageLayout to) {
    for (int i = 0; i < 4; i++) if (g_watch[i] && g_watch[i] == im) fprintf(stderr, "[upscale]   image %llx: layout %d to %d\n", (unsigned long long)im, (int)from, (int)to);
}
static VKAPI_ATTR void VKAPI_CALL barrier(VkCommandBuffer cb, VkPipelineStageFlags a, VkPipelineStageFlags b, VkDependencyFlags d, uint32_t n1, const VkMemoryBarrier *m, uint32_t n2, const VkBufferMemoryBarrier *bu, uint32_t n, const VkImageMemoryBarrier *im) {
    if (g_watch[0]) for (uint32_t i = 0; i < n; i++) change((uint64_t)im[i].image, im[i].oldLayout, im[i].newLayout);
    g_barrier(cb, a, b, d, n1, m, n2, bu, n, im);
}
static VKAPI_ATTR void VKAPI_CALL barrier2(VkCommandBuffer cb, const VkDependencyInfo *in) {
    if (g_watch[0]) for (uint32_t i = 0; i < in->imageMemoryBarrierCount; i++) change((uint64_t)in->pImageMemoryBarriers[i].image, in->pImageMemoryBarriers[i].oldLayout, in->pImageMemoryBarriers[i].newLayout);
    g_barrier2(cb, in);
}
static VKAPI_ATTR void VKAPI_CALL dispatch(VkCommandBuffer cb, uint32_t x, uint32_t y, uint32_t z) {
    static int see = -1;
    if (see < 0) { const char *e = getenv("BG3_UPSCALE_SEE"); see = e && atoi(e) > 0; }
    if (t.cb == cb && t.step == 1) {
        const int off = bg3_ab_off("upscale"), was = __atomic_exchange_n(&g_off, off, __ATOMIC_RELAXED);
        if (see && was != off) fprintf(stderr, "[upscale] from here: %s\n", off ? "the game's own" : "the other");
    }
    if (see && t.cb == cb && t.step && bg3_played_from) {
        const uint64_t n = bg3_world_frames - bg3_played_from;
        if (n == 3 || n == 300 || n == 900) {
            tell(x, y, z);
            if (t.step == 3) for (int i = 0; i < 3; i++) g_watch[i] = image_at(5 + i);
            if (t.step == 4) g_watch[3] = image_at(6);
            if (t.step == 7) memset(g_watch, 0, sizeof g_watch);
        }
    }
    if (t.cb == cb && t.step && wanted() && instead(cb)) return;
    g_dispatch(cb, x, y, z);
}
PFN_vkVoidFunction bg3_upscale_function(const char *name, PFN_vkVoidFunction f) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("BG3_UPSCALE_SEE"); on = (e && atoi(e) > 0) || wanted(); }
    if (!on || !f || !name) return f;
#define TAKE(n, keep, ours) if (!strcmp(name, n)) return keep = (__typeof__(keep))f, (PFN_vkVoidFunction)ours
    TAKE("vkCreateShaderModule", g_shader, shader);
    TAKE("vkCreateComputePipelines", g_pipelines, pipelines);
    TAKE("vkCreateImage", g_image, image);
    TAKE("vkCreateImageView", g_view, view);
    TAKE("vkBindBufferMemory", g_buffer, buffer);
    TAKE("vkBindBufferMemory2", g_buffer2, buffer2);
    TAKE("vkBindBufferMemory2KHR", g_buffer2, buffer2);
    TAKE("vkMapMemory", g_mapped, mapped);
    TAKE("vkUpdateDescriptorSets", g_update, update);
    TAKE("vkCmdBindPipeline", g_bind, bind);
    TAKE("vkCmdBindDescriptorSets", g_sets, sets);
    TAKE("vkCmdDispatch", g_dispatch, dispatch);
    TAKE("vkCreatePipelineLayout", g_layout, layout);
    TAKE("vkAllocateDescriptorSets", g_allocate, allocate);
    // Only to be told in the log, so not in front of every barrier of a player's
    static int see = -1;
    if (see < 0) { const char *e = getenv("BG3_UPSCALE_SEE"); see = e && atoi(e) > 0; }
    if (!see) return f;
    TAKE("vkCmdPipelineBarrier", g_barrier, barrier);
    TAKE("vkCmdPipelineBarrier2", g_barrier2, barrier2);
    TAKE("vkCmdPipelineBarrier2KHR", g_barrier2, barrier2);
#undef TAKE
    return f;
}
