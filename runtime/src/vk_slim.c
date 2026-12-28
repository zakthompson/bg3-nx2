// Large textures without their finest level. BG3_SLIM_TEXTURES=<side>: a compressed texture that is at least so many pixels wide or high, only sampled,
// and has its whole chain of smaller levels, is made half as wide and high, with one level less. That is a quarter of its memory. In Act 3 the
// textures from 1024 pixels on take about 280 MiB besides the cache for streamed ones (log 77), and at 640x360 their finest level is hardly ever used.
//
// The game knows nothing of it: whatever it says about such an image is changed on the way to the driver. Its level n is the driver's n - 1,
// and what concerns only level 0 is left out. Shaders look textures up by coordinates from 0 to 1, for which the size doesn't matter.
#include "vk_slim.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { SLOTS = 1 << 13, GONE = 1, FEW = 32 };
static uint64_t g_slim[SLOTS]; // open addressing by the image's handle; read without a lock
static struct { uint32_t w, h, format, levels, usage, filled, views; } g_what[SLOTS]; // as the game asked for it; the levels it has filled, a bit for each; views of it
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t g_images, g_odd; // how many there are; uses that weren't expected
static uint64_t g_pixels;        // left out

static PFN_vkCreateImage g_create;
static PFN_vkDestroyImage g_destroy;
static PFN_vkCreateImageView g_view;
static PFN_vkGetDeviceImageMemoryRequirements g_ask;
static PFN_vkCmdCopyBufferToImage g_fill;
static PFN_vkCmdCopyImageToBuffer g_read;
static PFN_vkCmdCopyImage g_copy;
static PFN_vkCmdPipelineBarrier g_barrier;
static PFN_vkCmdPipelineBarrier2 g_barrier2;
static PFN_vkCmdSetEvent2 g_set;
static PFN_vkCmdWaitEvents2 g_wait;

static uint32_t least(void) {
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("BG3_SLIM_TEXTURES");
        const int n = e ? atoi(e) : 0;
        v = n >= 256 ? n : 0;
        if (v) fprintf(stderr, "[slim] textures from %d pixels on without their finest level\n", v);
    }
    return (uint32_t)v;
}
static uint32_t slot(uint64_t h) { return (uint32_t)((h >> 4) * 0x9e3779b97f4a7c15ull >> 51); }
static int find(VkImage i) {
    const uint64_t h = (uint64_t)i;
    for (uint32_t k = slot(h), n = 0; n < SLOTS && h; k = (k + 1) % SLOTS, n++) {
        const uint64_t is = __atomic_load_n(&g_slim[k], __ATOMIC_ACQUIRE);
        if (is == h) return (int)k;
        if (!is) return -1;
    }
    return -1;
}
static int is_slim(VkImage i) { return find(i) >= 0; }
static int remember(uint64_t h, const VkImageCreateInfo *c) {
    int done = 0;
    pthread_mutex_lock(&g_lock);
    for (uint32_t k = slot(h), n = 0; n < SLOTS && !done; k = (k + 1) % SLOTS, n++)
        if (g_slim[k] <= GONE) {
            g_what[k].w = c->extent.width, g_what[k].h = c->extent.height, g_what[k].format = (uint32_t)c->format, g_what[k].levels = c->mipLevels, g_what[k].usage = c->usage, g_what[k].filled = g_what[k].views = 0;
            __atomic_store_n(&g_slim[k], h, __ATOMIC_RELEASE), g_images++, done = 1;
        }
    pthread_mutex_unlock(&g_lock);
    return done;
}
static void forget(uint64_t h) {
    pthread_mutex_lock(&g_lock);
    for (uint32_t k = slot(h), n = 0; n < SLOTS && g_slim[k]; k = (k + 1) % SLOTS, n++)
        if (g_slim[k] == h) {
            __atomic_store_n(&g_slim[k], GONE, __ATOMIC_RELEASE), g_images--;
            // Nothing follows: then this place and those before it that are gone can be empty again. Otherwise the table fills up with them over the hours, and every other image is looked for in all of it.
            if (!g_slim[(k + 1) % SLOTS])
                for (; g_slim[k] == GONE; k = (k + SLOTS - 1) % SLOTS) __atomic_store_n(&g_slim[k], 0, __ATOMIC_RELEASE);
            break;
        }
    pthread_mutex_unlock(&g_lock);
}
static void odd(const char *what) {
    if (__atomic_fetch_add(&g_odd, 1, __ATOMIC_RELAXED) < 10) fprintf(stderr, "[slim] not expected: %s\n", what);
}

static void list(void) { // BG3_SLIM_LOG=1: all of them, every 20 s at most
    static int on = -1;
    static time_t last;
    if (on < 0) on = getenv("BG3_SLIM_LOG") != NULL;
    const time_t now = on ? time(NULL) : 0;
    if (!on || now - last < 20) return;
    last = now;
    for (uint32_t k = 0; k < SLOTS; k++)
        if (g_slim[k] > GONE)
            fprintf(stderr, "[slim] there: %ux%u, format %u, usage 0x%x, %u levels, filled 0x%x, %u views\n", g_what[k].w, g_what[k].h, g_what[k].format, g_what[k].usage, g_what[k].levels, g_what[k].filled, g_what[k].views);
}
static int fits(const VkImageCreateInfo *c) {
    const uint32_t w = c->extent.width, h = c->extent.height, side = w > h ? w : h;
    if (side < least() || (w | h) % 8 || c->imageType != VK_IMAGE_TYPE_2D || c->arrayLayers != 1 || c->samples != VK_SAMPLE_COUNT_1_BIT || c->flags & VK_IMAGE_CREATE_SPARSE_BINDING_BIT) return 0;
    if (c->tiling != VK_IMAGE_TILING_OPTIMAL || c->format < VK_FORMAT_BC1_RGB_UNORM_BLOCK || c->format > VK_FORMAT_BC7_SRGB_BLOCK) return 0;
    if (!(c->usage & VK_IMAGE_USAGE_SAMPLED_BIT) || c->usage & ~(VkImageUsageFlags)(VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) return 0;
    return c->mipLevels >= 32u - (uint32_t)__builtin_clz(side) - 2; // all levels, or all but the smallest two
}
static VkImageCreateInfo slimmer(const VkImageCreateInfo *c) {
    VkImageCreateInfo s = *c;
    s.extent.width /= 2, s.extent.height /= 2, s.mipLevels--;
    return s;
}
static VkResult VKAPI_CALL slim_create(VkDevice dev, const VkImageCreateInfo *in, const VkAllocationCallbacks *a, VkImage *out) {
    if (!fits(in)) return g_create(dev, in, a, out);
    const VkImageCreateInfo s = slimmer(in);
    const VkResult r = g_create(dev, &s, a, out);
    if (r != VK_SUCCESS) return r;
    if (!remember((uint64_t)*out, in)) { // no slot: as the game wants it
        g_destroy(dev, *out, a);
        return g_create(dev, in, a, out);
    }
    const uint64_t pixels = __atomic_add_fetch(&g_pixels, (uint64_t)in->extent.width * in->extent.height, __ATOMIC_RELAXED);
    static uint32_t made;
    const uint32_t n = __atomic_add_fetch(&made, 1, __ATOMIC_RELAXED);
    if (n <= 8 || n % 32 == 0)
        fprintf(stderr, "[slim] %u made, %u there; the last %ux%u, format %d; finest levels left out so far: %llu million pixels\n", n, __atomic_load_n(&g_images, __ATOMIC_RELAXED), in->extent.width, in->extent.height, in->format,
                (unsigned long long)(pixels / 1000000));
    return r;
}
static void VKAPI_CALL slim_destroy(VkDevice dev, VkImage i, const VkAllocationCallbacks *a) {
    if (i && is_slim(i)) forget((uint64_t)i); // before the driver can give the handle to another image
    g_destroy(dev, i, a);
}
static void VKAPI_CALL slim_ask(VkDevice dev, const VkDeviceImageMemoryRequirements *in, VkMemoryRequirements2 *out) {
    if (!fits(in->pCreateInfo)) {
        g_ask(dev, in, out);
        return;
    }
    const VkImageCreateInfo s = slimmer(in->pCreateInfo);
    VkDeviceImageMemoryRequirements q = *in;
    q.pCreateInfo = &s;
    g_ask(dev, &q, out);
}
static int range(VkImageSubresourceRange *r) { // 0: nothing is left of it
    if (r->baseMipLevel) {
        r->baseMipLevel--;
        return 1;
    }
    if (r->levelCount == VK_REMAINING_MIP_LEVELS) return 1;
    return --r->levelCount != 0;
}
static VkResult VKAPI_CALL slim_view(VkDevice dev, const VkImageViewCreateInfo *in, const VkAllocationCallbacks *a, VkImageView *out) {
    list();
    const int k = find(in->image);
    if (k < 0) return g_view(dev, in, a, out);
    g_what[k].views++;
    static uint32_t told;
    if ((in->subresourceRange.baseMipLevel || (in->subresourceRange.levelCount != VK_REMAINING_MIP_LEVELS && in->subresourceRange.levelCount != g_what[k].levels)) && __atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) < 10)
        fprintf(stderr, "[slim] a view of %ux%u, format %u, %u levels: from %u on %u\n", g_what[k].w, g_what[k].h, g_what[k].format, g_what[k].levels, in->subresourceRange.baseMipLevel, in->subresourceRange.levelCount);
    VkImageViewCreateInfo v = *in;
    if (!range(&v.subresourceRange)) v.subresourceRange.levelCount = 1; // a view of the finest level alone: the next one instead
    return g_view(dev, &v, a, out);
}
static void VKAPI_CALL slim_fill(VkCommandBuffer cb, VkBuffer from, VkImage to, VkImageLayout l, uint32_t n, const VkBufferImageCopy *r) {
    if (!is_slim(to)) {
        g_fill(cb, from, to, l, n, r);
        return;
    }
    const int slot = find(to);
    for (uint32_t i = 0; i < n && slot >= 0; i++) g_what[slot].filled |= 1u << r[i].imageSubresource.mipLevel;
    VkBufferImageCopy part[FEW];
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (!r[i].imageSubresource.mipLevel) continue;
        part[k] = r[i], part[k++].imageSubresource.mipLevel--;
        if (k == FEW) g_fill(cb, from, to, l, k, part), k = 0;
    }
    if (k) g_fill(cb, from, to, l, k, part);
}
static void VKAPI_CALL slim_read(VkCommandBuffer cb, VkImage from, VkImageLayout l, VkBuffer to, uint32_t n, const VkBufferImageCopy *r) {
    if (!is_slim(from)) {
        g_read(cb, from, l, to, n, r);
        return;
    }
    odd("such a texture is read back");
    for (uint32_t i = 0; i < n; i++) {
        VkBufferImageCopy one = r[i];
        if (one.imageSubresource.mipLevel) one.imageSubresource.mipLevel--, g_read(cb, from, l, to, 1, &one);
    }
}
static void VKAPI_CALL slim_copy(VkCommandBuffer cb, VkImage from, VkImageLayout fl, VkImage to, VkImageLayout tl, uint32_t n, const VkImageCopy *r) {
    const uint32_t f = (uint32_t)is_slim(from), t = (uint32_t)is_slim(to);
    if (!f && !t) {
        g_copy(cb, from, fl, to, tl, n, r);
        return;
    }
    // The game itself makes smaller copies of textures that are far away, from level 3 on.
    for (uint32_t i = 0; i < n; i++) {
        VkImageCopy one = r[i];
        if (t) g_what[find(to)].filled |= 1u << one.dstSubresource.mipLevel;
        if (one.srcSubresource.mipLevel < f || one.dstSubresource.mipLevel < t) continue;
        one.srcSubresource.mipLevel -= f, one.dstSubresource.mipLevel -= t;
        g_copy(cb, from, fl, to, tl, 1, &one);
    }
}
static void VKAPI_CALL slim_barrier(VkCommandBuffer cb, VkPipelineStageFlags from, VkPipelineStageFlags to, VkDependencyFlags f, uint32_t nm, const VkMemoryBarrier *m, uint32_t nb, const VkBufferMemoryBarrier *b, uint32_t ni,
                                    const VkImageMemoryBarrier *in) {
    uint32_t first = 0;
    while (first < ni && !is_slim(in[first].image)) first++;
    if (first == ni) {
        g_barrier(cb, from, to, f, nm, m, nb, b, ni, in);
        return;
    }
    VkImageMemoryBarrier few[FEW], *p = ni <= FEW ? few : malloc(ni * sizeof *p);
    if (!p) abort();
    uint32_t k = 0;
    for (uint32_t i = 0; i < ni; i++) {
        p[k] = in[i];
        if (!is_slim(in[i].image) || range(&p[k].subresourceRange)) k++;
    }
    g_barrier(cb, from, to, f, nm, m, nb, b, k, p);
    if (p != few) free(p);
}
// The same for the newer way. Returns the list to free, or NULL if nothing was changed.
static VkImageMemoryBarrier2 *change(VkDependencyInfo *d) {
    uint32_t first = 0;
    while (first < d->imageMemoryBarrierCount && !is_slim(d->pImageMemoryBarriers[first].image)) first++;
    if (first == d->imageMemoryBarrierCount) return NULL;
    VkImageMemoryBarrier2 *p = malloc(d->imageMemoryBarrierCount * sizeof *p);
    if (!p) abort();
    uint32_t k = 0;
    for (uint32_t i = 0; i < d->imageMemoryBarrierCount; i++) {
        p[k] = d->pImageMemoryBarriers[i];
        if (!is_slim(p[k].image) || range(&p[k].subresourceRange)) k++;
    }
    d->pImageMemoryBarriers = p, d->imageMemoryBarrierCount = k;
    return p;
}
static void VKAPI_CALL slim_barrier2(VkCommandBuffer cb, const VkDependencyInfo *in) {
    VkDependencyInfo d = *in;
    VkImageMemoryBarrier2 *p = change(&d);
    g_barrier2(cb, &d);
    free(p);
}
static void VKAPI_CALL slim_set(VkCommandBuffer cb, VkEvent e, const VkDependencyInfo *in) {
    VkDependencyInfo d = *in;
    VkImageMemoryBarrier2 *p = change(&d);
    g_set(cb, e, &d);
    free(p);
}
static void VKAPI_CALL slim_wait(VkCommandBuffer cb, uint32_t n, const VkEvent *e, const VkDependencyInfo *in) {
    VkDependencyInfo *d = calloc(n ? n : 1, sizeof *d);
    VkImageMemoryBarrier2 **p = calloc(n ? n : 1, sizeof *p);
    if (!d || !p) abort();
    for (uint32_t i = 0; i < n; i++) d[i] = in[i], p[i] = change(&d[i]);
    g_wait(cb, n, e, d);
    for (uint32_t i = 0; i < n; i++) free(p[i]);
    free(p), free(d);
}

PFN_vkVoidFunction bg3_vk_slim_function(const char *name, PFN_vkVoidFunction host) {
    if (!host || !least()) return host;
#define TAKE(n, was, with) if (!strcmp(name, n)) return was = (__typeof__(was))host, (PFN_vkVoidFunction)with
#define TAKE_BOTH(n, was, with) TAKE(n, was, with); TAKE(n "KHR", was, with)
    TAKE("vkCreateImage", g_create, slim_create);
    TAKE("vkDestroyImage", g_destroy, slim_destroy);
    TAKE("vkCreateImageView", g_view, slim_view);
    TAKE_BOTH("vkGetDeviceImageMemoryRequirements", g_ask, slim_ask);
    TAKE("vkCmdCopyBufferToImage", g_fill, slim_fill);
    TAKE("vkCmdCopyImageToBuffer", g_read, slim_read);
    TAKE("vkCmdCopyImage", g_copy, slim_copy);
    TAKE("vkCmdPipelineBarrier", g_barrier, slim_barrier);
    TAKE_BOTH("vkCmdPipelineBarrier2", g_barrier2, slim_barrier2);
    TAKE_BOTH("vkCmdSetEvent2", g_set, slim_set);
    TAKE_BOTH("vkCmdWaitEvents2", g_wait, slim_wait);
#undef TAKE_BOTH
#undef TAKE
    return host;
}
