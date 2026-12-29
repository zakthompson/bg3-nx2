// The graphics chip rejects hidden pixels in whole blocks (ZCULL). From one pass to the next the driver (nvk_image.c) keeps the table for it only with
// depth images that nothing but drawing can write to. The game's say that they may be copied into (usage 0x27), so its G-buffer pass, which goes on with
// what the depth pass wrote, begins without the table. Seen in Just Cause 2's port to the Switch 2 (kierandevv, MIT): it leaves that usage out.
//
//   BG3_DEPTH_CULL=1  leaves it out, too, for images of one layer and level (the driver has no table for others).
//
// If such an image is written to by a copy after all, the table is wrong and things may be missing in the picture: the log says so.
#include "depth_cull.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { IMAGES = 256 };
static uint64_t g_image[IMAGES]; // 0: free
static PFN_vkCreateImage g_create;
static PFN_vkDestroyImage g_destroy;
static PFN_vkCmdCopyImage g_copy;
static PFN_vkCmdBlitImage g_blit;
static PFN_vkCmdCopyBufferToImage g_fill;
static PFN_vkCmdClearDepthStencilImage g_clear;
static PFN_vkCmdResolveImage g_resolve;
static int asked(void) {
    static int is = -1;
    if (is < 0) { const char *e = getenv("BG3_DEPTH_CULL"); is = e && atoi(e); }
    return is;
}
static void written(VkImage image, const char *by) {
    static unsigned told;
    for (int i = 0; i < IMAGES; i++) if (__atomic_load_n(&g_image[i], __ATOMIC_ACQUIRE) == (uint64_t)image) {
        if (__atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) < 10) fprintf(stderr, "[depth] !! %s writes to a depth image that has the table of hidden blocks: BG3_DEPTH_CULL=0 is needed\n", by);
        return;
    }
}
static VKAPI_ATTR VkResult VKAPI_CALL create(VkDevice d, const VkImageCreateInfo *in, const VkAllocationCallbacks *a, VkImage *out) {
    const int depth = in->format >= VK_FORMAT_D16_UNORM && in->format <= VK_FORMAT_D32_SFLOAT_S8_UINT && in->format != VK_FORMAT_S8_UINT;
    if (!depth || !(in->usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) || !(in->usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT) || in->arrayLayers != 1 || in->mipLevels != 1) return g_create(d, in, a, out);
    int at = 0;
    uint64_t none = 0;
    while (at < IMAGES && !__atomic_compare_exchange_n(&g_image[at], &none, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) at++, none = 0;
    if (at == IMAGES) return g_create(d, in, a, out); // couldn't be watched
    VkImageCreateInfo c = *in;
    c.usage &= ~(VkImageUsageFlags)VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const VkResult r = g_create(d, &c, a, out);
    __atomic_store_n(&g_image[at], r == VK_SUCCESS ? (uint64_t)*out : 0, __ATOMIC_RELEASE);
    static unsigned told;
    if (__atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) < 12) fprintf(stderr, "[depth] %ux%u, format %d: usage 0x%x instead of 0x%x, for the table of hidden blocks: %d\n", c.extent.width, c.extent.height, c.format, c.usage, in->usage, r);
    return r;
}
static VKAPI_ATTR void VKAPI_CALL destroy(VkDevice d, VkImage image, const VkAllocationCallbacks *a) {
    for (int i = 0; image && i < IMAGES; i++) if (__atomic_load_n(&g_image[i], __ATOMIC_ACQUIRE) == (uint64_t)image) __atomic_store_n(&g_image[i], 0, __ATOMIC_RELEASE);
    g_destroy(d, image, a);
}
static VKAPI_ATTR void VKAPI_CALL copy(VkCommandBuffer cb, VkImage s, VkImageLayout sl, VkImage t, VkImageLayout tl, uint32_t n, const VkImageCopy *r) { written(t, "vkCmdCopyImage"), g_copy(cb, s, sl, t, tl, n, r); }
static VKAPI_ATTR void VKAPI_CALL blit(VkCommandBuffer cb, VkImage s, VkImageLayout sl, VkImage t, VkImageLayout tl, uint32_t n, const VkImageBlit *r, VkFilter f) { written(t, "vkCmdBlitImage"), g_blit(cb, s, sl, t, tl, n, r, f); }
static VKAPI_ATTR void VKAPI_CALL fill(VkCommandBuffer cb, VkBuffer s, VkImage t, VkImageLayout tl, uint32_t n, const VkBufferImageCopy *r) { written(t, "vkCmdCopyBufferToImage"), g_fill(cb, s, t, tl, n, r); }
static VKAPI_ATTR void VKAPI_CALL clear(VkCommandBuffer cb, VkImage t, VkImageLayout tl, const VkClearDepthStencilValue *v, uint32_t n, const VkImageSubresourceRange *r) { written(t, "vkCmdClearDepthStencilImage"), g_clear(cb, t, tl, v, n, r); }
static VKAPI_ATTR void VKAPI_CALL resolve(VkCommandBuffer cb, VkImage s, VkImageLayout sl, VkImage t, VkImageLayout tl, uint32_t n, const VkImageResolve *r) { written(t, "vkCmdResolveImage"), g_resolve(cb, s, sl, t, tl, n, r); }
PFN_vkVoidFunction bg3_depth_cull_function(const char *name, PFN_vkVoidFunction f) {
    if (!f || !name || !asked()) return f;
#define MINE(vk, of, by) if (!strcmp(name, #vk)) return of = (PFN_##vk)f, (PFN_vkVoidFunction)by
    MINE(vkCreateImage, g_create, create);
    MINE(vkDestroyImage, g_destroy, destroy);
    MINE(vkCmdCopyImage, g_copy, copy);
    MINE(vkCmdBlitImage, g_blit, blit);
    MINE(vkCmdCopyBufferToImage, g_fill, fill);
    MINE(vkCmdClearDepthStencilImage, g_clear, clear);
    MINE(vkCmdResolveImage, g_resolve, resolve);
    return f;
}
