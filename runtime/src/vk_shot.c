// Saves what the game presents, to see its picture from the test harness and from the console without a capture card.
// A thread waits for the copy and writes the file, so that a picture doesn't hold up the game. Off unless BG3_SHOT_EVERY is set.
#include "../../platform/os/vulkan.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    VkDevice dev;
    VkSwapchainKHR sc;
    VkFormat format;
    uint32_t w, h, images_n;
    VkImage images[8];
    VkCommandPool pool;
    VkCommandBuffer cb;
    VkSemaphore copied;
    VkFence fence;
    VkBuffer buf;
    VkDeviceMemory mem;
    const uint8_t *pixels;
    uint64_t next;
    int n;
    PFN_vkBeginCommandBuffer begin;
    PFN_vkEndCommandBuffer end;
    PFN_vkCmdPipelineBarrier barrier;
    PFN_vkCmdCopyImageToBuffer copy;
    PFN_vkQueueSubmit submit;
    PFN_vkWaitForFences wait;
    PFN_vkResetFences reset;
} g;
static uint32_t g_writing;

static uint64_t every_ns(void) {
    static int64_t v = -1;
    if (v < 0) {
        const char *e = getenv("BG3_SHOT_EVERY");
        v = e ? (int64_t)(atof(e) * 1e9) : 0;
    }
    return (uint64_t)v;
}

VkImageUsageFlags bg3_shot_usage(void) { return every_ns() ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0; }

void bg3_shot_swapchain(PFN_vkGetInstanceProcAddr gipa, PFN_vkGetDeviceProcAddr gdpa, VkInstance instance, VkPhysicalDevice pd, VkDevice dev,
                        uint32_t queue_family, VkSwapchainKHR sc, const VkSwapchainCreateInfoKHR *ci) {
    if (!every_ns()) return;
    while (__atomic_load_n(&g_writing, __ATOMIC_ACQUIRE)) os_sleep_ns(1000000); // it uses the buffer
#define DEV(name) PFN_##name name = (PFN_##name)gdpa(dev, #name)
    DEV(vkGetSwapchainImagesKHR); DEV(vkCreateCommandPool); DEV(vkAllocateCommandBuffers); DEV(vkCreateBuffer); DEV(vkGetBufferMemoryRequirements);
    DEV(vkAllocateMemory); DEV(vkBindBufferMemory); DEV(vkMapMemory); DEV(vkDestroyBuffer); DEV(vkFreeMemory); DEV(vkDeviceWaitIdle);
    DEV(vkCreateSemaphore); DEV(vkCreateFence);
    if (g.buf) {
        vkDeviceWaitIdle(dev);
        vkDestroyBuffer(dev, g.buf, NULL);
        vkFreeMemory(dev, g.mem, NULL);
        g.buf = VK_NULL_HANDLE;
    }
    g.sc = VK_NULL_HANDLE;
    g.begin = (PFN_vkBeginCommandBuffer)gdpa(dev, "vkBeginCommandBuffer");
    g.end = (PFN_vkEndCommandBuffer)gdpa(dev, "vkEndCommandBuffer");
    g.barrier = (PFN_vkCmdPipelineBarrier)gdpa(dev, "vkCmdPipelineBarrier");
    g.copy = (PFN_vkCmdCopyImageToBuffer)gdpa(dev, "vkCmdCopyImageToBuffer");
    g.submit = (PFN_vkQueueSubmit)gdpa(dev, "vkQueueSubmit");
    g.wait = (PFN_vkWaitForFences)gdpa(dev, "vkWaitForFences");
    g.reset = (PFN_vkResetFences)gdpa(dev, "vkResetFences");
    g.images_n = 8;
    if (vkGetSwapchainImagesKHR(dev, sc, &g.images_n, g.images) < 0) return;
    if (g.dev != dev) {
        VkCommandPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = queue_family,
                                      .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT};
        if (vkCreateCommandPool(dev, &pi, NULL, &g.pool)) return;
        VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g.pool, .commandBufferCount = 1};
        VkSemaphoreCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkAllocateCommandBuffers(dev, &ai, &g.cb) || vkCreateSemaphore(dev, &si, NULL, &g.copied) || vkCreateFence(dev, &fi, NULL, &g.fence)) return;
        *(void **)g.cb = *(void **)dev; // the loader's table, if there is a loader
        g.dev = dev;
    }
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = (VkDeviceSize)ci->imageExtent.width * ci->imageExtent.height * 4,
                             .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    if (vkCreateBuffer(dev, &bi, NULL, &g.buf)) return;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev, g.buf, &req);
    VkPhysicalDeviceMemoryProperties mp;
    ((PFN_vkGetPhysicalDeviceMemoryProperties)gipa(instance, "vkGetPhysicalDeviceMemoryProperties"))(pd, &mp);
    VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    uint32_t type;
    for (int pass = 0; pass < 2; pass++, want &= ~(VkMemoryPropertyFlags)VK_MEMORY_PROPERTY_HOST_CACHED_BIT) { // cached is faster to read
        type = 0;
        while (type < mp.memoryTypeCount && !((req.memoryTypeBits >> type & 1) && (mp.memoryTypes[type].propertyFlags & want) == want)) type++;
        if (type < mp.memoryTypeCount) break;
    }
    VkMemoryAllocateInfo mi = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = type};
    if (type == mp.memoryTypeCount || vkAllocateMemory(dev, &mi, NULL, &g.mem) || vkBindBufferMemory(dev, g.buf, g.mem, 0) ||
        vkMapMemory(dev, g.mem, 0, VK_WHOLE_SIZE, 0, (void **)&g.pixels)) return;
    g.format = ci->imageFormat, g.w = ci->imageExtent.width, g.h = ci->imageExtent.height, g.sc = sc;
}

// Writing the file takes seconds on the console's card. Until it is done there is no next picture.
typedef struct { uint8_t head[54 + 2]; uint32_t pixel[]; } Bmp; // the file begins at head + 2

static int write_file(const char *path) {
    uint32_t n = g.w * g.h, size = n * 4;
    Bmp *bmp = malloc(sizeof *bmp + size);
    if (!bmp) return 0;
    uint8_t *head = memset(bmp->head, 0, sizeof bmp->head) + 2;
    const uint32_t file = size + 54, at = 54, info = 40, bits = 1 | 32u << 16;
    const int32_t h = -(int32_t)g.h; // top row first
    memcpy(head, "BM", 2), memcpy(head + 2, &file, 4), memcpy(head + 10, &at, 4), memcpy(head + 14, &info, 4), memcpy(head + 18, &g.w, 4);
    memcpy(head + 22, &h, 4), memcpy(head + 26, &bits, 4), memcpy(head + 34, &size, 4);
    memcpy(bmp->pixel, g.pixels, size);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t p = bmp->pixel[i];
        switch (g.format) { // BMP wants 0xXXRRGGBB
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32: p = (p >> 2 & 255) << 16 | (p >> 12 & 255) << 8 | (p >> 22 & 255); break;
        case VK_FORMAT_A2R10G10B10_UNORM_PACK32: p = (p >> 22 & 255) << 16 | (p >> 12 & 255) << 8 | (p >> 2 & 255); break;
        case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SRGB: p = (p & 255) << 16 | (p & 0xff00) | (p >> 16 & 255); break;
        default: break;
        }
        bmp->pixel[i] = p | 0xff000000;
    }
    FILE *f = fopen(path, "wb");
    int ok = 0;
    if (f) {
        setvbuf(f, NULL, _IONBF, 0);
        ok = fwrite(head, 54 + size, 1, f) == 1;
        ok &= !fclose(f);
    }
    free(bmp);
    return ok;
}
static void save(void *unused) {
    (void)unused;
    const char *dir = getenv("BG3_SHOT_DIR");
    char path[512];
    snprintf(path, sizeof path, "%s/shot-%03d.bmp", dir ? dir : ".", g.n++);
    // Without a limit: the chip still uses the buffer until then.
    int ok = !g.wait(g.dev, 1, &g.fence, VK_TRUE, UINT64_MAX) && write_file(path);
    fprintf(stderr, "[shot] %s (%ux%u, format %d)%s\n", path, g.w, g.h, g.format, ok ? "" : ": couldn't write it");
    __atomic_store_n(&g_writing, 0, __ATOMIC_RELEASE);
}

const VkSemaphore *bg3_shot_present(VkQueue queue, const VkPresentInfoKHR *pi) {
    uint64_t now = os_monotonic_ns();
    if (!every_ns() || now < g.next || __atomic_load_n(&g_writing, __ATOMIC_ACQUIRE) || !pi || pi->swapchainCount != 1 || !g.sc || pi->pSwapchains[0] != g.sc || pi->waitSemaphoreCount > 8 ||
        pi->pImageIndices[0] >= g.images_n) return NULL;
    g.next = now + every_ns();
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    if (g.begin(g.cb, &bi)) return NULL;
    VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
                              .oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                              .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .image = g.images[pi->pImageIndices[0]], .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    g.barrier(g.cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    VkBufferImageCopy c = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {g.w, g.h, 1}};
    g.copy(g.cb, b.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g.buf, 1, &c);
    b.oldLayout = b.newLayout, b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT, b.dstAccessMask = 0;
    g.barrier(g.cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    g.end(g.cb);
    VkPipelineStageFlags stages[8];
    for (int i = 0; i < 8; i++) stages[i] = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = pi->waitSemaphoreCount, .pWaitSemaphores = pi->pWaitSemaphores,
                       .pWaitDstStageMask = stages, .commandBufferCount = 1, .pCommandBuffers = &g.cb,
                       .signalSemaphoreCount = 1, .pSignalSemaphores = &g.copied};
    g.reset(g.dev, 1, &g.fence);
    if (g.submit(queue, 1, &si, g.fence)) return NULL;
    __atomic_store_n(&g_writing, 1, __ATOMIC_RELEASE);
    if (os_thread_start(save, NULL, 0x10000)) save(NULL);
    return &g.copied;
}
