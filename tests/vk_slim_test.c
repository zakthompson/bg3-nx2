// The layer that makes large textures without their finest level: against a driver that only writes down what it is told.
#include "../runtime/src/vk_slim.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { printf("vk_slim_test: line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static VkImageCreateInfo made, asked;
static VkImageViewCreateInfo view;
static uint64_t next = 0x1000;
static uint32_t copies, regions, barriers, waits;
static VkBufferImageCopy filled[64];
static VkImageCopy copied[8];
static VkImageMemoryBarrier old_way[40];
static VkImageMemoryBarrier2 new_way[40];

static VkResult VKAPI_CALL create(VkDevice d, const VkImageCreateInfo *c, const VkAllocationCallbacks *a, VkImage *o) { (void)d, (void)a; made = *c, *o = (VkImage)(next += 0x10); return VK_SUCCESS; }
static void VKAPI_CALL destroy(VkDevice d, VkImage i, const VkAllocationCallbacks *a) { (void)d, (void)i, (void)a; }
static VkResult VKAPI_CALL make_view(VkDevice d, const VkImageViewCreateInfo *c, const VkAllocationCallbacks *a, VkImageView *o) { (void)d, (void)a, (void)o; view = *c; return VK_SUCCESS; }
static void VKAPI_CALL ask(VkDevice d, const VkDeviceImageMemoryRequirements *i, VkMemoryRequirements2 *o) { (void)d, (void)o; asked = *i->pCreateInfo; }
static void VKAPI_CALL fill(VkCommandBuffer c, VkBuffer b, VkImage i, VkImageLayout l, uint32_t n, const VkBufferImageCopy *r) { (void)c, (void)b, (void)i, (void)l; memcpy(filled + regions, r, n * sizeof *r), regions += n; }
static void VKAPI_CALL copy(VkCommandBuffer c, VkImage f, VkImageLayout fl, VkImage t, VkImageLayout tl, uint32_t n, const VkImageCopy *r) { (void)c, (void)f, (void)fl, (void)t, (void)tl; memcpy(copied + copies, r, n * sizeof *r), copies += n; }
static void VKAPI_CALL barrier(VkCommandBuffer c, VkPipelineStageFlags a, VkPipelineStageFlags b, VkDependencyFlags f, uint32_t nm, const VkMemoryBarrier *m, uint32_t nb, const VkBufferMemoryBarrier *bb, uint32_t n, const VkImageMemoryBarrier *i) {
    (void)c, (void)a, (void)b, (void)f, (void)nm, (void)m, (void)nb, (void)bb; memcpy(old_way, i, n * sizeof *i), barriers = n;
}
static void VKAPI_CALL barrier2(VkCommandBuffer c, const VkDependencyInfo *d) { (void)c; memcpy(new_way, d->pImageMemoryBarriers, d->imageMemoryBarrierCount * sizeof *new_way), barriers = d->imageMemoryBarrierCount; }
static void VKAPI_CALL wait_events(VkCommandBuffer c, uint32_t n, const VkEvent *e, const VkDependencyInfo *d) { (void)e; waits = n, barrier2(c, &d[n - 1]); }

#define GET(type, name, host) type name = (type)bg3_vk_slim_function(&#type[4], (PFN_vkVoidFunction)host)
static VkImageCreateInfo texture(uint32_t w, uint32_t h, uint32_t levels, VkFormat f) {
    return (VkImageCreateInfo){.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = f, .extent = {w, h, 1}, .mipLevels = levels, .arrayLayers = 1, .samples = 1,
                               .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
}

int main(void) {
    setenv("BG3_SLIM_TEXTURES", "1024", 1);
    GET(PFN_vkCreateImage, new_image, create);
    GET(PFN_vkDestroyImage, drop, destroy);
    GET(PFN_vkCreateImageView, new_view, make_view);
    GET(PFN_vkGetDeviceImageMemoryRequirements, need, ask);
    GET(PFN_vkCmdCopyBufferToImage, upload, fill);
    GET(PFN_vkCmdCopyImage, move, copy);
    GET(PFN_vkCmdPipelineBarrier, change, barrier);
    PFN_vkCmdPipelineBarrier2 change2 = (PFN_vkCmdPipelineBarrier2)bg3_vk_slim_function("vkCmdPipelineBarrier2KHR", (PFN_vkVoidFunction)barrier2);
    GET(PFN_vkCmdWaitEvents2, wait_for, wait_events);
    CHECK(new_image != create && change2 != barrier2 && bg3_vk_slim_function("vkCmdDraw", (PFN_vkVoidFunction)create) == (PFN_vkVoidFunction)create);

    // What is made smaller, and what isn't
    VkImage big, small, target;
    VkImageCreateInfo c = texture(2048, 1024, 12, VK_FORMAT_BC7_SRGB_BLOCK);
    new_image(0, &c, NULL, &big);
    CHECK(made.extent.width == 1024 && made.extent.height == 512 && made.mipLevels == 11 && c.mipLevels == 12);
    VkDeviceImageMemoryRequirements q = {.pCreateInfo = &c};
    VkMemoryRequirements2 r;
    need(0, &q, &r); // has to say what the image will really take
    CHECK(asked.extent.width == 1024 && asked.mipLevels == 11);
    c = texture(512, 512, 10, VK_FORMAT_BC7_SRGB_BLOCK), new_image(0, &c, NULL, &small);
    CHECK(made.extent.width == 512 && made.mipLevels == 10);
    c = texture(2048, 2048, 1, VK_FORMAT_BC7_SRGB_BLOCK), new_image(0, &c, NULL, &target); // the interface's: one level only
    CHECK(made.extent.width == 2048);
    c = texture(2048, 2048, 12, VK_FORMAT_R8G8B8A8_UNORM), new_image(0, &c, NULL, &target);
    CHECK(made.extent.width == 2048);
    c = texture(2048, 2048, 12, VK_FORMAT_BC1_RGB_UNORM_BLOCK), c.usage |= VK_IMAGE_USAGE_STORAGE_BIT, new_image(0, &c, NULL, &target);
    CHECK(made.extent.width == 2048);

    // Views
    VkImageViewCreateInfo v = {.image = big, .subresourceRange = {1, 0, 12, 0, 1}};
    new_view(0, &v, NULL, NULL);
    CHECK(view.subresourceRange.baseMipLevel == 0 && view.subresourceRange.levelCount == 11);
    v.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS, new_view(0, &v, NULL, NULL);
    CHECK(view.subresourceRange.levelCount == VK_REMAINING_MIP_LEVELS);
    v.subresourceRange.levelCount = 1, new_view(0, &v, NULL, NULL); // the finest alone: the next one
    CHECK(view.subresourceRange.baseMipLevel == 0 && view.subresourceRange.levelCount == 1);
    v.subresourceRange.baseMipLevel = 3, v.subresourceRange.levelCount = 2, new_view(0, &v, NULL, NULL);
    CHECK(view.subresourceRange.baseMipLevel == 2 && view.subresourceRange.levelCount == 2);
    v.image = small, new_view(0, &v, NULL, NULL);
    CHECK(view.subresourceRange.baseMipLevel == 3);

    // Uploads: more of them than fit in one go, each fourth for the finest level
    VkBufferImageCopy up[48] = {0};
    for (uint32_t i = 0; i < 48; i++) up[i].imageSubresource.mipLevel = i % 4, up[i].bufferOffset = i;
    upload(0, 0, big, 0, 48, up);
    CHECK(regions == 36);
    for (uint32_t i = 0; i < 36; i++) CHECK(filled[i].bufferOffset % 4 == filled[i].imageSubresource.mipLevel + 1);
    regions = 0, upload(0, 0, big, 0, 1, up);
    CHECK(regions == 0);
    upload(0, 0, small, 0, 1, up);
    CHECK(regions == 1 && filled[0].imageSubresource.mipLevel == 0);

    // The game's own smaller copy of a texture, from level 3 on
    VkImageCopy m[2] = {{.srcSubresource = {1, 3, 0, 1}, .dstSubresource = {1, 0, 0, 1}, .extent = {256, 128, 1}}, {.srcSubresource = {1, 0, 0, 1}, .dstSubresource = {1, 1, 0, 1}}};
    move(0, big, 0, small, 0, 2, m);
    CHECK(copies == 1 && copied[0].srcSubresource.mipLevel == 2 && copied[0].dstSubresource.mipLevel == 0 && copied[0].extent.width == 256);

    // Barriers, both ways, few and many
    VkImageMemoryBarrier b[40] = {0};
    for (uint32_t i = 0; i < 40; i++) b[i].image = i % 2 ? big : small, b[i].subresourceRange = (VkImageSubresourceRange){1, i % 4 == 3, 1, 0, 1};
    change(0, 0, 0, 0, 0, NULL, 0, NULL, 40, b); // of those for `big` every other one is for the finest level alone
    CHECK(barriers == 30);
    for (uint32_t i = 0; i < 30; i++) CHECK(old_way[i].subresourceRange.baseMipLevel == 0 && old_way[i].subresourceRange.levelCount == 1);
    VkImageMemoryBarrier2 b2[2] = {{.image = big, .subresourceRange = {1, 0, 1, 0, 1}}, {.image = big, .subresourceRange = {1, 0, 12, 0, 1}}};
    VkDependencyInfo d[2] = {{.imageMemoryBarrierCount = 1, .pImageMemoryBarriers = b2}, {.imageMemoryBarrierCount = 2, .pImageMemoryBarriers = b2}};
    change2(0, &d[1]);
    CHECK(barriers == 1 && new_way[0].subresourceRange.levelCount == 11 && b2[1].subresourceRange.levelCount == 12);
    change2(0, &d[0]);
    CHECK(barriers == 0);
    wait_for(0, 2, NULL, d);
    CHECK(waits == 2 && barriers == 1 && new_way[0].subresourceRange.levelCount == 11);

    // Gone: another image with the same handle isn't one of them
    drop(0, big, NULL);
    v.image = big, new_view(0, &v, NULL, NULL);
    CHECK(view.subresourceRange.baseMipLevel == 3);
    for (uint32_t i = 0; i < 20000; i++) { // the table's places are used again
        c = texture(1024, 1024, 11, VK_FORMAT_BC1_RGB_UNORM_BLOCK), new_image(0, &c, NULL, &big);
        CHECK(made.mipLevels == 10);
        v.image = big, new_view(0, &v, NULL, NULL);
        CHECK(view.subresourceRange.baseMipLevel == 2);
        drop(0, big, NULL);
    }
    VkImage many[600]; // and many at once, gone in another order: nothing may be left of them
    for (uint32_t round = 0; round < 40; round++) {
        for (uint32_t i = 0; i < 600; i++) new_image(0, &c, NULL, &many[i]);
        for (uint32_t i = 0; i < 600; i++) CHECK(is_slim(many[i]));
        for (uint32_t i = 0; i < 600; i++) {
            drop(0, many[i * 7 % 600], NULL);
            CHECK(!is_slim(many[i * 7 % 600]) && (i == 599 || is_slim(many[(i + 1) * 7 % 600])));
        }
    }
    uint32_t left = 0;
    for (uint32_t i = 0; i < SLOTS; i++) left += g_slim[i] != 0;
    CHECK(left == 0);
    puts("vk_slim_test: ok");
}
