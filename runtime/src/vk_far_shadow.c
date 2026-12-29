// The sun has two shadow maps, one for what is near and one for the rest. The second is the most expensive pass of Act 3: half of
// all draws and 2.8 million triangles. Little changes in it from one frame to the next, so with BG3_FAR_SHADOW=<n> it is only drawn
// every n-th frame. In between it is copied back from a copy of ours, as its memory is used for other images later in the frame.
//
// When the player walks, the map moves along: by whole texels, always in the same direction and size. What we keep then lies where
// the map was before, so the matrix with which the light finds its place in the map must be the earlier one, too. The game writes that
// matrix anew for every frame; we correct its three numbers for the position just before the frame is sent.
//
// All this is decided at vkQueueSubmit. The pass has a command buffer of its own, which can be left out, and by then the game has
// written all constants. We only do so if we recognize everything: a pass that is alone in its command buffer and draws into one
// layer of a depth image; the constants of its camera (224 bytes, set 0); and among the constants of the sun (544 bytes) a matrix
// that is that camera's. Else the pass is drawn as ever.
//
// What moves then throws a shadow that moves half as often. So this is only done while the graphics chip has too little time: from
// 90% of a frame on, until it is less than 80. BG3_FAR_SHADOW_ALWAYS=1, or BG3_AB=far:<s>, unless it is 0: whether it has or not.
//
// With BG3_SHADOW_PARTS (shadow_parts.c) several passes draw the map one after the other, the later ones on top of the first. Then all
// of them are left out, and the copy is made after the last.
#include "vk_far_shadow.h"
#include "chip_time.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { VIEW = 224, SUN = 544, CASCADES = 4, FURTHEST = 24, PARTS = 8 }; // sizes of the constants; texels that the map may have moved
// The game rounds these sizes up to what the driver wants: 64 bytes on the console, so 256 and 576 there.
static int is_size(VkDeviceSize range, VkDeviceSize size) { return range >= size && range <= (size + 63) / 64 * 64; }
enum { SETS = 1 << 16, BUFFERS = 1 << 14, RECORDINGS = 1 << 12, MEMORIES = 1024, LAYOUTS = 1024, TARGETS = 256, SUNS = 8 };
volatile int bg3_vk_far_hold;

typedef struct { uint32_t n, binding[16], count[16]; } Layout; // the dynamic buffers of constants, in the order of their bindings
typedef struct { uint64_t buffer, at; uint32_t place; } Constants; // place: which of the dynamic offsets
typedef struct { uint64_t set; const Layout *layout; Constants view, sun; } Set;
typedef struct { uint64_t buffer, memory, at; } Buffer;
typedef struct { uint64_t image, view, framebuffer; uint32_t layer, w, h; VkFormat format; } Target; // one of the three is set
typedef struct {
    uint64_t cb;
    uint32_t passes, suns;
    Target target; // image 0: none that we know
    Constants view, sun[SUNS]; // at: with the dynamic offset
} Recording;

static Set g_set[SETS];
static Buffer g_buffer[BUFFERS];
static Recording g_recording[RECORDINGS];
static struct { uint64_t layout; Layout is; } g_layout[LAYOUTS];
static struct { uint64_t memory; uint8_t *start; } g_memory[MEMORIES];
static Target g_target[TARGETS];
static uint32_t g_sets_n, g_buffers_n, g_recordings_n, g_broken;
static uint64_t g_frame;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static struct {
    VkDevice dev;
    VkCommandPool pool;
    VkPhysicalDeviceMemoryProperties types;
    PFN_vkGetDeviceProcAddr get;
    Target of; // whose copy it is
    VkImage copy;
    VkCommandBuffer save, restore;
    float view[VIEW / 4]; // the camera with which it was drawn
    uint64_t frame;       // when it was drawn or taken over last
    uint32_t taken, made; // times it was taken over since it was drawn; copies made so far
    int kept, took;       // took: the frame `frame` took it over
    float *corrected[RECORDINGS / 64]; // the light's constants of this frame that have been
    uint32_t corrected_n;
} g_far;
static struct { uint32_t drawn, taken, moved, unknown, parts; uint64_t told; } g_count; // parts: at the most

static int every(void) {
    static int v = -1;
    if (v < 0) v = getenv("BG3_FAR_SHADOW") ? atoi(getenv("BG3_FAR_SHADOW")) : 1;
    return v;
}
static int always(void) {
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("BG3_FAR_SHADOW_ALWAYS"), *ab = getenv("BG3_AB");
        v = e ? atoi(e) > 0 : ab && strstr(ab, "far") != NULL;
    }
    return v;
}
static void broken(const char *what) {
    if (!__atomic_exchange_n(&g_broken, 1, __ATOMIC_RELAXED)) fprintf(stderr, "[far] every frame draws its far shadows: %s\n", what);
}

// ---- Tables. What is in them stays; a handle that comes again gets its old place. Reading needs no lock.
static uint32_t hash_of(uint64_t h) { return (uint32_t)((h ^ h >> 33) * 0xff51afd7ed558ccdull >> 40); }
#define PLACE(table, size, key, handle, found)                                              \
    do {                                                                                    \
        (found) = NULL;                                                                     \
        for (uint32_t i_ = hash_of(handle), n_ = 0; n_ < (size); i_++, n_++) {              \
            const uint64_t k_ = __atomic_load_n(&(table)[i_ % (size)].key, __ATOMIC_ACQUIRE); \
            if (k_ == (handle)) (found) = &(table)[i_ % (size)];                            \
            if (k_ == (handle) || !k_) break;                                               \
        }                                                                                   \
    } while (0)
#define ADD(table, size, key, handle, count, found) /* with the lock */                     \
    do {                                                                                    \
        PLACE(table, size, key, handle, found);                                             \
        if (!(found) && (count) < (size) / 4 * 3) {                                         \
            uint32_t i_ = hash_of(handle);                                                  \
            while ((table)[i_ % (size)].key) i_++;                                          \
            (found) = &(table)[i_ % (size)], (count)++;                                     \
            __atomic_store_n(&(found)->key, (handle), __ATOMIC_RELEASE);                    \
        } else if (!(found)) broken(#table " is full");                                     \
    } while (0)

static Recording *recording(VkCommandBuffer cb) {
    Recording *r;
    PLACE(g_recording, RECORDINGS, cb, (uint64_t)cb, r);
    return r;
}

// ---- What the game makes
static PFN_vkCreateDescriptorSetLayout g_create_layout;
static PFN_vkAllocateDescriptorSets g_allocate;
static PFN_vkUpdateDescriptorSets g_update;
static PFN_vkCreateBuffer g_create_buffer;
static PFN_vkBindBufferMemory g_bind_buffer;
static PFN_vkBindBufferMemory2 g_bind_buffer2;
static PFN_vkMapMemory g_map;
static PFN_vkUnmapMemory g_unmap;
static PFN_vkFreeMemory g_free;
static PFN_vkCreateImage g_create_image;
static PFN_vkDestroyImage g_destroy_image;
static PFN_vkCreateImageView g_create_view;
static PFN_vkCreateFramebuffer g_create_framebuffer;
static PFN_vkBeginCommandBuffer g_begin;
static PFN_vkCmdBeginRenderPass g_begin_pass;
static PFN_vkCmdBindDescriptorSets g_bind_sets;
static PFN_vkQueueSubmit g_submit;
static PFN_vkQueueSubmit2 g_submit2;
static PFN_vkQueuePresentKHR g_present;

static VKAPI_ATTR VkResult VKAPI_CALL far_create_layout(VkDevice d, const VkDescriptorSetLayoutCreateInfo *in, const VkAllocationCallbacks *a, VkDescriptorSetLayout *out) {
    const VkResult r = g_create_layout(d, in, a, out);
    if (r) return r;
    Layout l = {0};
    for (uint32_t i = 0; i < in->bindingCount; i++) {
        const VkDescriptorSetLayoutBinding *b = &in->pBindings[i];
        if ((b->descriptorType != VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC && b->descriptorType != VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC) || !b->descriptorCount) continue;
        if (l.n == 16) return broken("a layout has too many dynamic buffers"), r;
        uint32_t k = l.n++;
        for (; k && l.binding[k - 1] > b->binding; k--) l.binding[k] = l.binding[k - 1], l.count[k] = l.count[k - 1];
        l.binding[k] = b->binding, l.count[k] = b->descriptorCount;
    }
    pthread_mutex_lock(&g_lock);
    int at = -1;
    for (int i = 0; i < LAYOUTS && (at < 0 || g_layout[at].layout != (uint64_t)*out); i++)
        if (g_layout[i].layout == (uint64_t)*out || (!g_layout[i].layout && at < 0)) at = i;
    if (at >= 0) g_layout[at].layout = (uint64_t)*out, g_layout[at].is = l;
    else broken("too many layouts");
    pthread_mutex_unlock(&g_lock);
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL far_allocate(VkDevice d, const VkDescriptorSetAllocateInfo *in, VkDescriptorSet *out) {
    const VkResult r = g_allocate(d, in, out);
    if (r || g_broken) return r;
    pthread_mutex_lock(&g_lock);
    for (uint32_t i = 0; i < in->descriptorSetCount; i++) {
        const Layout *l = NULL;
        for (int k = 0; k < LAYOUTS && g_layout[k].layout && !l; k++) if (g_layout[k].layout == (uint64_t)in->pSetLayouts[i]) l = &g_layout[k].is;
        Set *s;
        if (l && l->n) ADD(g_set, SETS, set, (uint64_t)out[i], g_sets_n, s);
        else PLACE(g_set, SETS, set, (uint64_t)out[i], s);
        if (s) s->layout = l, s->view.buffer = 0, s->sun.buffer = 0;
    }
    pthread_mutex_unlock(&g_lock);
    return r;
}
static void written(const VkWriteDescriptorSet *w) {
    if (w->descriptorType != VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) return;
    Set *s;
    PLACE(g_set, SETS, set, (uint64_t)w->dstSet, s);
    if (!s || !s->layout) return;
    uint32_t place = w->dstArrayElement;
    for (uint32_t i = 0; i < s->layout->n && s->layout->binding[i] < w->dstBinding; i++) place += s->layout->count[i];
    for (uint32_t i = 0; i < w->descriptorCount; i++, place++) {
        const VkDescriptorBufferInfo *b = &w->pBufferInfo[i];
        const Constants c = {(uint64_t)b->buffer, b->offset, place};
        // What was at this place before is gone, whatever comes there now.
        if (s->view.place == place) s->view.buffer = 0;
        if (s->sun.place == place) s->sun.buffer = 0;
        if (is_size(b->range, VIEW) && (!s->view.buffer || place < s->view.place)) s->view = c; // the first is the camera of the pass
        if (is_size(b->range, SUN)) s->sun = c;
    }
}
static VKAPI_ATTR void VKAPI_CALL far_update(VkDevice d, uint32_t n, const VkWriteDescriptorSet *w, uint32_t copies, const VkCopyDescriptorSet *c) {
    for (uint32_t i = 0; i < n; i++) written(&w[i]);
    g_update(d, n, w, copies, c);
}
static VKAPI_ATTR VkResult VKAPI_CALL far_create_buffer(VkDevice d, const VkBufferCreateInfo *in, const VkAllocationCallbacks *a, VkBuffer *out) {
    const VkResult r = g_create_buffer(d, in, a, out);
    if (r || g_broken) return r;
    Buffer *b;
    pthread_mutex_lock(&g_lock);
    if (in->usage & VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT) ADD(g_buffer, BUFFERS, buffer, (uint64_t)*out, g_buffers_n, b);
    else PLACE(g_buffer, BUFFERS, buffer, (uint64_t)*out, b);
    if (b) b->memory = 0;
    pthread_mutex_unlock(&g_lock);
    return r;
}
static void placed(VkBuffer buffer, VkDeviceMemory m, VkDeviceSize at) {
    Buffer *b;
    PLACE(g_buffer, BUFFERS, buffer, (uint64_t)buffer, b);
    if (b) b->at = at, b->memory = (uint64_t)m;
}
static VKAPI_ATTR VkResult VKAPI_CALL far_bind_buffer(VkDevice d, VkBuffer b, VkDeviceMemory m, VkDeviceSize at) {
    const VkResult r = g_bind_buffer(d, b, m, at);
    if (!r) placed(b, m, at);
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL far_bind_buffer2(VkDevice d, uint32_t n, const VkBindBufferMemoryInfo *in) {
    const VkResult r = g_bind_buffer2(d, n, in);
    for (uint32_t i = 0; !r && i < n; i++) placed(in[i].buffer, in[i].memory, in[i].memoryOffset);
    return r;
}
static void mapped(VkDeviceMemory m, uint8_t *start) {
    pthread_mutex_lock(&g_lock);
    int at = -1;
    for (int i = 0; i < MEMORIES && (at < 0 || g_memory[at].memory != (uint64_t)m); i++)
        if (g_memory[i].memory == (uint64_t)m || (!g_memory[i].memory && at < 0)) at = i;
    if (at >= 0 && (start || g_memory[at].memory)) g_memory[at].start = start, g_memory[at].memory = start ? (uint64_t)m : 0;
    pthread_mutex_unlock(&g_lock);
}
static VKAPI_ATTR VkResult VKAPI_CALL far_map(VkDevice d, VkDeviceMemory m, VkDeviceSize at, VkDeviceSize size, VkMemoryMapFlags flags, void **out) {
    const VkResult r = g_map(d, m, at, size, flags, out);
    if (!r) mapped(m, (uint8_t *)*out - at);
    return r;
}
static VKAPI_ATTR void VKAPI_CALL far_unmap(VkDevice d, VkDeviceMemory m) { mapped(m, NULL), g_unmap(d, m); }
static VKAPI_ATTR void VKAPI_CALL far_free(VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks *a) {
    if (m) mapped(m, NULL);
    g_free(d, m, a);
}
static float *start_of(const Constants *c) { // with the lock
    Buffer *b;
    if (!c->buffer) return NULL;
    PLACE(g_buffer, BUFFERS, buffer, c->buffer, b);
    for (int i = 0; b && b->memory && i < MEMORIES; i++) if (g_memory[i].memory == b->memory) return (float *)(void *)(g_memory[i].start + b->at + c->at);
    return NULL;
}
// Images, their views and framebuffers of these: few, as only layered depth images count.
static void add_target(Target t) { // with the lock
    for (int i = 0; i < TARGETS; i++) {
        Target *o = &g_target[i];
        if ((o->image || o->view || o->framebuffer) && (!t.framebuffer || o->framebuffer != t.framebuffer) && (t.framebuffer || !t.view || o->view != t.view || o->framebuffer)) continue;
        *o = t;
        return;
    }
    broken("too many shadow maps");
}
static VKAPI_ATTR VkResult VKAPI_CALL far_create_image(VkDevice d, const VkImageCreateInfo *in, const VkAllocationCallbacks *a, VkImage *out) {
    const VkResult r = g_create_image(d, in, a, out);
    const VkImageUsageFlags need = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (r || in->arrayLayers < 2 || in->mipLevels != 1 || in->samples != VK_SAMPLE_COUNT_1_BIT || (in->usage & need) != need || in->extent.width > 2048 || in->extent.width < 512) return r;
    if (in->format != VK_FORMAT_D16_UNORM && in->format != VK_FORMAT_D32_SFLOAT) return r;
    pthread_mutex_lock(&g_lock);
    add_target((Target){.image = (uint64_t)*out, .w = in->extent.width, .h = in->extent.height, .format = in->format});
    pthread_mutex_unlock(&g_lock);
    return r;
}
static VKAPI_ATTR void VKAPI_CALL far_destroy_image(VkDevice d, VkImage image, const VkAllocationCallbacks *a) {
    pthread_mutex_lock(&g_lock);
    for (int i = 0; image && i < TARGETS; i++) if (g_target[i].image == (uint64_t)image) g_target[i] = (Target){0};
    if (image && g_far.of.image == (uint64_t)image) g_far.of = (Target){0}, g_far.kept = 0;
    pthread_mutex_unlock(&g_lock);
    g_destroy_image(d, image, a);
}
static VKAPI_ATTR VkResult VKAPI_CALL far_create_view(VkDevice d, const VkImageViewCreateInfo *in, const VkAllocationCallbacks *a, VkImageView *out) {
    const VkResult r = g_create_view(d, in, a, out);
    if (r) return r;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < TARGETS; i++) if (g_target[i].view == (uint64_t)*out && !g_target[i].framebuffer) g_target[i] = (Target){0}; // an earlier one
    for (int i = 0; in->subresourceRange.layerCount == 1 && i < TARGETS; i++)
        if (g_target[i].image == (uint64_t)in->image && !g_target[i].view) {
            Target t = g_target[i];
            t.view = (uint64_t)*out, t.layer = in->subresourceRange.baseArrayLayer;
            add_target(t);
            break;
        }
    pthread_mutex_unlock(&g_lock);
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL far_create_framebuffer(VkDevice d, const VkFramebufferCreateInfo *in, const VkAllocationCallbacks *a, VkFramebuffer *out) {
    const VkResult r = g_create_framebuffer(d, in, a, out);
    if (r) return r;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < TARGETS; i++) if (g_target[i].framebuffer == (uint64_t)*out) g_target[i] = (Target){0};
    for (int i = 0; in->attachmentCount == 1 && !(in->flags & VK_FRAMEBUFFER_CREATE_IMAGELESS_BIT) && i < TARGETS; i++)
        if (g_target[i].view == (uint64_t)in->pAttachments[0] && !g_target[i].framebuffer) {
            Target t = g_target[i];
            t.framebuffer = (uint64_t)*out;
            add_target(t);
            break;
        }
    pthread_mutex_unlock(&g_lock);
    return r;
}

// ---- What it records
static VKAPI_ATTR VkResult VKAPI_CALL far_begin(VkCommandBuffer cb, const VkCommandBufferBeginInfo *in) {
    Recording *r = recording(cb);
    if (!r && !g_broken) {
        pthread_mutex_lock(&g_lock);
        ADD(g_recording, RECORDINGS, cb, (uint64_t)cb, g_recordings_n, r);
        pthread_mutex_unlock(&g_lock);
    }
    if (r) r->passes = r->suns = 0, r->target.image = 0, r->view.buffer = 0;
    return g_begin(cb, in);
}
static VKAPI_ATTR void VKAPI_CALL far_begin_pass(VkCommandBuffer cb, const VkRenderPassBeginInfo *in, VkSubpassContents contents) {
    Recording *r = recording(cb);
    if (r && !r->passes++ && contents == VK_SUBPASS_CONTENTS_INLINE) {
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < TARGETS; i++)
            if (g_target[i].framebuffer == (uint64_t)in->framebuffer && in->renderArea.extent.width == g_target[i].w && in->renderArea.extent.height == g_target[i].h) r->target = g_target[i];
        pthread_mutex_unlock(&g_lock);
    }
    g_begin_pass(cb, in, contents);
}
static VKAPI_ATTR void VKAPI_CALL far_bind_sets(VkCommandBuffer cb, VkPipelineBindPoint point, VkPipelineLayout layout, uint32_t first, uint32_t n, const VkDescriptorSet *sets,
                                                uint32_t offsets_n, const uint32_t *offsets) {
    Recording *r = NULL;
    for (uint32_t i = 0, before = 0; i < n && offsets_n && !g_broken; i++) {
        Set *s;
        PLACE(g_set, SETS, set, (uint64_t)sets[i], s);
        if (!s || !s->layout) continue;
        const int camera = s->view.buffer && first + i == 0 && point == VK_PIPELINE_BIND_POINT_GRAPHICS;
        if ((camera || s->sun.buffer) && (r || (r = recording(cb)))) {
            if (camera && r->target.image && !r->view.buffer && before + s->view.place < offsets_n)
                r->view = s->view, r->view.at += offsets[before + s->view.place];
            if (s->sun.buffer && before + s->sun.place < offsets_n) {
                const uint64_t at = s->sun.at + offsets[before + s->sun.place];
                uint32_t k = 0;
                while (k < r->suns && (r->sun[k].buffer != s->sun.buffer || r->sun[k].at != at)) k++;
                if (k == r->suns && k < SUNS) r->sun[k] = (Constants){s->sun.buffer, at, 0}, r->suns++;
            }
        }
        for (uint32_t k = 0; k < s->layout->n; k++) before += s->layout->count[k];
    }
    g_bind_sets(cb, point, layout, first, n, sets, offsets_n, offsets);
}

// ---- The copy
static int make_copy(const Target *t) { // with the lock
#define DEV(name) PFN_##name name = (PFN_##name)g_far.get(g_far.dev, #name)
    DEV(vkCreateImage); DEV(vkGetImageMemoryRequirements); DEV(vkAllocateMemory); DEV(vkBindImageMemory); DEV(vkAllocateCommandBuffers);
    DEV(vkBeginCommandBuffer); DEV(vkEndCommandBuffer); DEV(vkCmdPipelineBarrier); DEV(vkCmdCopyImage);
#undef DEV
    if (g_far.made++ == 32) return broken("the shadow map is made anew all the time"), 0;
    if (!g_far.copy || t->w != g_far.of.w || t->h != g_far.of.h || t->format != g_far.of.format) { // the old one may be in use, and is a few MiB at the most
        const VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = t->format, .extent = {t->w, t->h, 1}, .mipLevels = 1,
                                      .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
        if (vkCreateImage(g_far.dev, &ii, NULL, &g_far.copy)) return broken("no copy"), 0;
        VkMemoryRequirements need;
        vkGetImageMemoryRequirements(g_far.dev, g_far.copy, &need);
        uint32_t type = 0;
        while (type < g_far.types.memoryTypeCount && (!(need.memoryTypeBits >> type & 1) || !(g_far.types.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))) type++;
        const VkMemoryAllocateInfo mi = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = need.size, .memoryTypeIndex = type};
        VkDeviceMemory m;
        if (type == g_far.types.memoryTypeCount || vkAllocateMemory(g_far.dev, &mi, NULL, &m) || vkBindImageMemory(g_far.dev, g_far.copy, m, 0)) return broken("no memory for the copy"), 0;
    }
    const VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g_far.pool, .commandBufferCount = 2};
    VkCommandBuffer cb[2];
    if (vkAllocateCommandBuffers(g_far.dev, &ai, cb)) return broken("no command buffers"), 0;
    const VkPipelineStageFlags tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkAccessFlags depth = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkImageCopy whole = {.srcSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1}, .dstSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1}, .extent = {t->w, t->h, 1}};
    for (int back = 0; back < 2; back++) {
        const VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT};
        const VkImageLayout theirs = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, during = back ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        const VkAccessFlags use = back ? VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_TRANSFER_READ_BIT;
        VkImageMemoryBarrier b[2] = {{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = depth, .dstAccessMask = use, .oldLayout = theirs, .newLayout = during,
                                      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = (VkImage)t->image,
                                      .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, t->layer, 1}}};
        b[1] = b[0]; // ours; when it is written its old contents don't matter
        b[1].image = g_far.copy, b[1].subresourceRange.baseArrayLayer = 0, b[1].oldLayout = back ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED, b[1].newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, b[1].dstAccessMask = back ? VK_ACCESS_TRANSFER_READ_BIT : VK_ACCESS_TRANSFER_WRITE_BIT;
        if (vkBeginCommandBuffer(cb[back], &bi)) return broken("a command buffer can't be recorded"), 0;
        vkCmdPipelineBarrier(cb[back], tests | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 2, b);
        VkImageCopy c = whole;
        if (back) c.dstSubresource.baseArrayLayer = t->layer, vkCmdCopyImage(cb[back], g_far.copy, VK_IMAGE_LAYOUT_GENERAL, (VkImage)t->image, during, 1, &c);
        else c.srcSubresource.baseArrayLayer = t->layer, vkCmdCopyImage(cb[back], (VkImage)t->image, during, g_far.copy, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
        b[0].oldLayout = during, b[0].newLayout = theirs, b[0].srcAccessMask = use, b[0].dstAccessMask = depth;
        vkCmdPipelineBarrier(cb[back], VK_PIPELINE_STAGE_TRANSFER_BIT, tests, 0, 0, NULL, 0, NULL, 1, b);
        if (vkEndCommandBuffer(cb[back])) return broken("a command buffer can't be recorded"), 0;
    }
    g_far.save = cb[0], g_far.restore = cb[1], g_far.of = *t, g_far.kept = 0;
    return 1;
}

// ---- The matrices
// The camera of a map: 16 numbers from the world to it, its position in 12 to 14; then 16 of the projection, which only scales.
// The light's matrix goes on to texture coordinates: x = scale * x / 2, y the other way round. It counts from the player's camera,
// so only its first three rows can be compared.
static int is_of(const float *sun, const float *view) {
    const float sx = view[16] * 0.5f, sy = view[21] * -0.5f, sz = view[26];
    for (int i = 0; i < 3; i++) {
        const float *m = sun + 4 * i, *v = view + 4 * i;
        if (!(fabsf(m[0] - sx * v[0]) <= 1e-3f * fabsf(sx) && fabsf(m[1] - sy * v[1]) <= 1e-3f * fabsf(sy) && fabsf(m[2] - sz * v[2]) <= 1e-3f * fabsf(sz))) return 0;
    }
    return sx != 0 && sy != 0 && sz != 0;
}
static int cascade_of(const float *sun, const float *view) { // -1: none
    for (int i = CASCADES - 1; i >= 0; i--) if (is_of(sun + 16 + 16 * i, view)) return i;
    return -1;
}
static int only_moved(const float *a, const float *b) {
    return !memcmp(a, b, 12 * sizeof *a) && !memcmp(a + 16, b + 16, 16 * sizeof *a) && fabsf(a[12] - b[12]) * a[16] * 0.5f * (float)g_far.of.w <= FURTHEST &&
           fabsf(a[13] - b[13]) * a[21] * 0.5f * (float)g_far.of.h <= FURTHEST && fabsf((a[14] - b[14]) * a[26]) <= 0.05f;
}

// ---- Sending
typedef struct { VkCommandBuffer pass[PARTS], instead, after; uint32_t parts; int out; } Change; // out: isn't drawn, instead comes in place of the first part; else after follows the last
static int part_of(const Change *c, VkCommandBuffer cb) { // -1: none
    for (uint32_t i = 0; i < c->parts; i++) if (c->pass[i] == cb) return (int)i;
    return -1;
}
static void tell(void) {
    const uint64_t now = os_monotonic_ns();
    if (now - g_count.told < 10000000000ull) return;
    if (g_count.told) fprintf(stderr, "[far] far shadows drawn in %u frames, taken over in %u; not taken over: %u moved too far or new, %u not understood; at most %u parts; %u sets, %u buffers\n", g_count.drawn, g_count.taken, g_count.moved, g_count.unknown, g_count.parts, g_sets_n, g_buffers_n);
    memset(&g_count, 0, sizeof g_count);
    g_count.told = now;
}
static Change decide(const VkCommandBuffer *cb, uint32_t n) {
    Change c = {0};
    if (g_broken || !g_far.dev) return c;
    pthread_mutex_lock(&g_lock);
    float *sun[RECORDINGS / 64];
    uint32_t suns = 0;
    const Recording *candidate[32];
    uint32_t candidates = 0;
    for (uint32_t i = 0; i < n; i++) {
        const Recording *r = recording(cb[i]);
        if (!r) continue;
        if (r->passes == 1 && r->target.image && r->view.buffer && candidates < 32) candidate[candidates++] = r;
        for (uint32_t k = 0; k < r->suns; k++) {
            float *p = start_of(&r->sun[k]);
            uint32_t j = 0;
            while (j < suns && sun[j] != p) j++;
            if (p && j == suns && suns < sizeof sun / sizeof *sun) sun[suns++] = p;
        }
    }
    // The one of the furthest matrix, but not of the first: that is the map for what is near.
    const Recording *far = NULL;
    const float *view = NULL;
    int cascade = 0;
    for (uint32_t i = 0; i < candidates; i++) {
        const float *v = start_of(&candidate[i]->view);
        for (uint32_t k = 0; v && k < suns; k++) {
            const int of = cascade_of(sun[k], v);
            if (of > cascade) far = candidate[i], view = v, cascade = of;
        }
    }
    for (uint32_t i = 0; far && i < candidates; i++) {
        const float *v = start_of(&candidate[i]->view);
        if (!v || candidate[i]->target.image != far->target.image || candidate[i]->target.layer != far->target.layer || memcmp(v, view, VIEW)) continue;
        if (c.parts == PARTS) { broken("too many parts"), c.parts = 0, far = NULL; break; }
        c.pass[c.parts++] = (VkCommandBuffer)candidate[i]->cb;
    }
    if (c.parts > g_count.parts) g_count.parts = c.parts;
    if (candidates && !far) g_count.unknown++;
    if (far) {
        const Target *t = &far->target;
        const int same = g_far.kept && g_far.of.image == t->image && g_far.of.layer == t->layer;
        const int may = g_far.frame + 1 == g_frame && g_far.taken + 1 < (uint32_t)every() && !bg3_vk_far_hold && !bg3_ab_off("far") && (bg3_chip_busy() || always());
        const int again = same && g_far.took && g_far.frame == g_frame; // the rest of a map that was taken over in this frame
        if ((again || (same && may)) && only_moved(g_far.view, view)) {
            const float by[3] = {(g_far.view[12] - view[12]) * view[16] * 0.5f, (g_far.view[13] - view[13]) * view[21] * -0.5f, (g_far.view[14] - view[14]) * view[26]};
            if (!again) g_far.corrected_n = 0;
            for (uint32_t k = 0; k < suns; k++) {
                float *m = sun[k] + 16 + 16 * cascade;
                uint32_t j = 0;
                while (j < g_far.corrected_n && g_far.corrected[j] != sun[k]) j++;
                if (j < g_far.corrected_n || j == sizeof sun / sizeof *sun) continue;
                g_far.corrected[g_far.corrected_n++] = sun[k];
                for (int i = 0; i < 3 && cascade_of(sun[k], view) == cascade; i++) m[12 + i] += by[i];
            }
            c.out = 1;
            if (!again) c.instead = g_far.restore, g_far.taken++, g_far.frame = g_frame, g_far.took = 1, g_count.taken++;
        } else {
            g_count.moved += same && may, g_count.drawn++;
            g_far.kept = g_far.took = 0;
            if ((g_far.of.image == t->image && g_far.of.layer == t->layer && g_far.save) || make_copy(t)) {
                c.after = g_far.save, g_far.kept = 1, g_far.taken = 0, g_far.frame = g_frame;
                memcpy(g_far.view, view, sizeof g_far.view);
            }
        }
    }
    tell();
    pthread_mutex_unlock(&g_lock);
    return c;
}
static VKAPI_ATTR VkResult VKAPI_CALL far_submit(VkQueue q, uint32_t n, const VkSubmitInfo *in, VkFence fence) {
    uint32_t total = 0, k = 0;
    for (uint32_t i = 0; i < n; i++) total += in[i].commandBufferCount;
    if (total < 2 || g_broken) return g_submit(q, n, in, fence);
    VkCommandBuffer *cb = malloc((2 * (size_t)total + 1) * sizeof *cb), *out = cb ? cb + total : NULL;
    VkSubmitInfo *s = malloc(n * sizeof *s);
    VkResult r;
    if (cb && s) {
        for (uint32_t i = 0; i < n; i++) memcpy(cb + k, in[i].pCommandBuffers, in[i].commandBufferCount * sizeof *cb), k += in[i].commandBufferCount;
        const Change c = decide(cb, total);
        for (uint32_t i = 0; i < n; i++) {
            s[i] = in[i], s[i].pCommandBuffers = out, s[i].commandBufferCount = 0;
            for (uint32_t j = 0; j < in[i].commandBufferCount; j++) {
                const VkCommandBuffer b = in[i].pCommandBuffers[j];
                const int part = part_of(&c, b);
                const VkCommandBuffer send = part < 0 || !c.out ? b : part ? NULL : c.instead;
                if (send) *out++ = send, s[i].commandBufferCount++;
                if (part >= 0 && part + 1 == (int)c.parts && c.after) *out++ = c.after, s[i].commandBufferCount++;
            }
        }
        r = g_submit(q, n, c.parts ? s : in, fence);
    } else r = g_submit(q, n, in, fence);
    free(cb), free(s);
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL far_submit2(VkQueue q, uint32_t n, const VkSubmitInfo2 *in, VkFence fence) {
    uint32_t total = 0, k = 0;
    for (uint32_t i = 0; i < n; i++) total += in[i].commandBufferInfoCount;
    if (total < 2 || g_broken) return g_submit2(q, n, in, fence);
    VkCommandBuffer *cb = malloc(total * sizeof *cb);
    VkCommandBufferSubmitInfo *all = malloc(((size_t)total + 1) * sizeof *all), *out = all;
    VkSubmitInfo2 *s = malloc(n * sizeof *s);
    VkResult r;
    if (cb && all && s) {
        for (uint32_t i = 0; i < n; i++) for (uint32_t j = 0; j < in[i].commandBufferInfoCount; j++) cb[k++] = in[i].pCommandBufferInfos[j].commandBuffer;
        const Change c = decide(cb, total);
        for (uint32_t i = 0; i < n; i++) {
            s[i] = in[i], s[i].pCommandBufferInfos = out, s[i].commandBufferInfoCount = 0;
            for (uint32_t j = 0; j < in[i].commandBufferInfoCount; j++) {
                const int part = part_of(&c, in[i].pCommandBufferInfos[j].commandBuffer);
                const VkCommandBuffer send = part < 0 || !c.out ? in[i].pCommandBufferInfos[j].commandBuffer : part ? NULL : c.instead;
                if (send) *out = in[i].pCommandBufferInfos[j], out->commandBuffer = send, out++, s[i].commandBufferInfoCount++;
                if (part >= 0 && part + 1 == (int)c.parts && c.after) *out = in[i].pCommandBufferInfos[j], out->commandBuffer = c.after, out++, s[i].commandBufferInfoCount++;
            }
        }
        r = g_submit2(q, n, c.parts ? s : in, fence);
    } else r = g_submit2(q, n, in, fence);
    free(cb), free(all), free(s);
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL far_present(VkQueue q, const VkPresentInfoKHR *in) {
    __atomic_fetch_add(&g_frame, 1, __ATOMIC_RELAXED);
    return g_present(q, in);
}

void bg3_vk_far_device(PFN_vkGetInstanceProcAddr gipa, PFN_vkGetDeviceProcAddr gdpa, VkInstance instance, VkPhysicalDevice gpu, VkDevice dev, uint32_t queue_family) {
    if (every() < 2 || g_far.dev) return;
    PFN_vkGetPhysicalDeviceMemoryProperties types = (PFN_vkGetPhysicalDeviceMemoryProperties)gipa(instance, "vkGetPhysicalDeviceMemoryProperties");
    PFN_vkCreateCommandPool pool = (PFN_vkCreateCommandPool)gdpa(dev, "vkCreateCommandPool");
    const VkCommandPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = queue_family};
    if (!types || !pool || pool(dev, &pi, NULL, &g_far.pool)) return;
    types(gpu, &g_far.types);
    g_far.get = gdpa;
    g_far.dev = dev;
}
PFN_vkVoidFunction bg3_vk_far_function(const char *name, PFN_vkVoidFunction driver) {
    if (every() < 2 || !driver) return driver;
#define OURS(vk, to, ours) if (!strcmp(name, #vk)) return to = (PFN_##vk)driver, (PFN_vkVoidFunction)ours
    OURS(vkCreateDescriptorSetLayout, g_create_layout, far_create_layout);
    OURS(vkAllocateDescriptorSets, g_allocate, far_allocate);
    OURS(vkUpdateDescriptorSets, g_update, far_update);
    OURS(vkCreateBuffer, g_create_buffer, far_create_buffer);
    OURS(vkBindBufferMemory, g_bind_buffer, far_bind_buffer);
    OURS(vkBindBufferMemory2, g_bind_buffer2, far_bind_buffer2);
    OURS(vkBindBufferMemory2KHR, g_bind_buffer2, far_bind_buffer2);
    OURS(vkMapMemory, g_map, far_map);
    OURS(vkUnmapMemory, g_unmap, far_unmap);
    OURS(vkFreeMemory, g_free, far_free);
    OURS(vkCreateImage, g_create_image, far_create_image);
    OURS(vkDestroyImage, g_destroy_image, far_destroy_image);
    OURS(vkCreateImageView, g_create_view, far_create_view);
    OURS(vkCreateFramebuffer, g_create_framebuffer, far_create_framebuffer);
    OURS(vkBeginCommandBuffer, g_begin, far_begin);
    OURS(vkCmdBeginRenderPass, g_begin_pass, far_begin_pass);
    OURS(vkCmdBindDescriptorSets, g_bind_sets, far_bind_sets);
    OURS(vkQueueSubmit, g_submit, far_submit);
    OURS(vkQueueSubmit2, g_submit2, far_submit2);
    OURS(vkQueueSubmit2KHR, g_submit2, far_submit2);
    OURS(vkQueuePresentKHR, g_present, far_present);
    return driver;
}
