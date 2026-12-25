// Draws the frame rate and the longest recent frame in the top left corner of what the game presents (BG3_SHOW_FPS=1), as
// "29.8 FPS  MAX 41 MS": frames per second over the last second, and the longest time between two frames in the last three.
// A frame counts when the graphics chip is done with it. When the game hands it over says little: with several frames under way
// it may hand over two at once and then wait for twice as long, while on the screen they are evenly spaced.
// The letters are rectangles filled by vkCmdClearAttachments, so this needs no shaders, textures or memory.
#include "vk_ab.h"
#include "vk_queue.h"
#include "vk_slow.h"
#include "../../platform/os/vulkan.h"
#include "../../platform/os/os.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern volatile uint64_t bg3_world_frames;
enum { IMAGES = 8, RECTS = 512, TIMES = 512 };
static struct {
    VkDevice dev;
    VkSwapchainKHR sc;
    uint32_t w, h, images_n;
    VkRenderPass pass;
    VkCommandPool pool;
    struct {
        VkImageView view;
        VkFramebuffer fb;
        VkCommandBuffer cb;
        VkSemaphore done;
        VkFence fence;
        int busy;
        unsigned drawn; // the version of the text in cb
        int recorded;
    } image[IMAGES];
    PFN_vkBeginCommandBuffer begin;
    PFN_vkEndCommandBuffer end;
    PFN_vkCmdBeginRenderPass begin_pass;
    PFN_vkCmdEndRenderPass end_pass;
    PFN_vkCmdClearAttachments clear;
    PFN_vkQueueSubmit submit;
    PFN_vkWaitForFences wait;
    PFN_vkResetFences reset;
    PFN_vkGetFenceStatus status;
} g;

static int wanted(void) {
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("BG3_SHOW_FPS");
        v = e && atoi(e);
    }
    return v;
}

// ---- The text
static char g_text[32] = "0.0 FPS"; // until the first frames are done
static unsigned g_version;
// Frames that the chip isn't done with yet, the oldest first. The lock also guards their fences and the times.
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t g_under_way[IMAGES], g_under_way_n;
static uint64_t g_at[TIMES]; // when the last frames were done
static unsigned g_done_n;

static void done(uint64_t now) { // with the lock: the oldest is
    memmove(g_under_way, g_under_way + 1, --g_under_way_n * sizeof *g_under_way);
    if (g_done_n) bg3_ab_frame((double)(now - g_at[(g_done_n - 1) % TIMES]) / 1e6, bg3_world_frames);
    g_at[g_done_n++ % TIMES] = now;
}
static void watch(void *unused) {
    (void)unused;
    os_thread_name("frames");
    for (;;) {
        pthread_mutex_lock(&g_lock);
        while (g_under_way_n && g.status(g.dev, g.image[*g_under_way].fence) == VK_SUCCESS) done(os_monotonic_ns());
        pthread_mutex_unlock(&g_lock);
        os_sleep_ns(400000);
    }
}
static void count_frames(void) { // with the lock
    static uint64_t next;
    const unsigned n = g_done_n;
    const uint64_t *at = g_at, now = n ? at[(n - 1) % TIMES] : 0;
    if (now < next || n < 3) return;
    next = now + 500000000;
    uint64_t longest = 0, later = now, second = 0;
    unsigned in_second = 0;
    for (unsigned i = 1; i < TIMES && i < n && now - later < 3000000000; i++) {
        uint64_t t = at[(n - 1 - i) % TIMES];
        if (later - t > longest) longest = later - t;
        if (now - later < 1000000000) in_second = i, second = now - t;
        later = t;
    }
    snprintf(g_text, sizeof g_text, "%.1f FPS  MAX %llu MS", in_second * 1e9 / (double)second, (unsigned long long)(longest + 500000) / 1000000);
    g_version++;
}

// ---- The letters, five by seven; the highest of five bits is on the left
static const struct { char c; uint8_t row[7]; } FONT[] = {
    {'0', {14, 17, 19, 21, 25, 17, 14}}, {'1', {4, 12, 4, 4, 4, 4, 14}},      {'2', {14, 17, 1, 2, 4, 8, 31}},    {'3', {31, 2, 4, 2, 1, 17, 14}},
    {'4', {2, 6, 10, 18, 31, 2, 2}},     {'5', {31, 16, 30, 1, 1, 17, 14}},   {'6', {6, 8, 16, 30, 17, 17, 14}},  {'7', {31, 1, 2, 4, 8, 8, 8}},
    {'8', {14, 17, 17, 14, 17, 17, 14}}, {'9', {14, 17, 17, 15, 1, 2, 12}},   {'.', {0, 0, 0, 0, 0, 12, 12}},     {'F', {31, 16, 16, 30, 16, 16, 16}},
    {'P', {30, 17, 17, 30, 16, 16, 16}}, {'S', {15, 16, 16, 14, 1, 1, 30}},   {'M', {17, 27, 21, 21, 17, 17, 17}}, {'A', {14, 17, 17, 31, 17, 17, 17}},
    {'X', {17, 17, 10, 4, 10, 17, 17}},
};
static uint32_t letters(VkClearRect *out, int32_t x, int32_t y, uint32_t size) {
    uint32_t n = 0;
    for (const char *c = g_text; *c; c++, x += 6 * (int32_t)size) {
        size_t f = 0;
        while (f < sizeof FONT / sizeof *FONT && FONT[f].c != *c) f++;
        if (f == sizeof FONT / sizeof *FONT) continue; // a space
        for (int row = 0; row < 7; row++)
            for (int a = 0; a < 5; a++) {
                int b = a;
                while (b < 5 && FONT[f].row[row] >> (4 - b) & 1) b++;
                if (b == a || n == RECTS) continue;
                out[n++] = (VkClearRect){{{x + a * (int32_t)size, y + row * (int32_t)size}, {(uint32_t)(b - a) * size, size}}, 0, 1};
                a = b;
            }
    }
    return n;
}
static int record(uint32_t i) {
    static VkClearRect rect[RECTS];
    const uint32_t size = g.h / 360 ? g.h / 360 : 1, edge = 4 * size;
    VkClearRect box = {{{(int32_t)edge, (int32_t)edge}, {((uint32_t)strlen(g_text) * 6 + 5) * size, 13 * size}}, 0, 1};
    if (box.rect.offset.x + box.rect.extent.width > g.w || box.rect.offset.y + box.rect.extent.height > g.h) return 0;
    uint32_t n = letters(rect, (int32_t)(edge + 3 * size), (int32_t)(edge + 3 * size), size);
    VkCommandBuffer cb = g.image[i].cb;
    VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    if (g.begin(cb, &bi)) return 0;
    VkRenderPassBeginInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = g.pass, .framebuffer = g.image[i].fb,
                                .renderArea = box.rect};
    g.begin_pass(cb, &ri, VK_SUBPASS_CONTENTS_INLINE);
    VkClearAttachment black = {VK_IMAGE_ASPECT_COLOR_BIT, 0, {.color = {.float32 = {0, 0, 0, 1}}}};
    VkClearAttachment white = {VK_IMAGE_ASPECT_COLOR_BIT, 0, {.color = {.float32 = {1, 1, 1, 1}}}};
    g.clear(cb, 1, &black, 1, &box);
    if (n) g.clear(cb, 1, &white, n, rect);
    g.end_pass(cb);
    if (g.end(cb)) return 0;
    g.image[i].drawn = g_version, g.image[i].recorded = 1;
    return 1;
}

// ---- With the swapchain
void bg3_fps_destroy_swapchain(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev, VkSwapchainKHR sc) {
    if (!g.pool || g.dev != dev || g.sc != sc) return;
    ((PFN_vkDeviceWaitIdle)gdpa(dev, "vkDeviceWaitIdle"))(dev);
    pthread_mutex_lock(&g_lock);
    g_under_way_n = 0;
    pthread_mutex_unlock(&g_lock);
    for (uint32_t i = 0; i < g.images_n; i++) {
        ((PFN_vkDestroyFramebuffer)gdpa(dev, "vkDestroyFramebuffer"))(dev, g.image[i].fb, NULL);
        ((PFN_vkDestroyImageView)gdpa(dev, "vkDestroyImageView"))(dev, g.image[i].view, NULL);
        ((PFN_vkDestroySemaphore)gdpa(dev, "vkDestroySemaphore"))(dev, g.image[i].done, NULL);
        ((PFN_vkDestroyFence)gdpa(dev, "vkDestroyFence"))(dev, g.image[i].fence, NULL);
    }
    ((PFN_vkDestroyRenderPass)gdpa(dev, "vkDestroyRenderPass"))(dev, g.pass, NULL);
    ((PFN_vkDestroyCommandPool)gdpa(dev, "vkDestroyCommandPool"))(dev, g.pool, NULL);
    memset(&g, 0, sizeof g);
}
static int create(PFN_vkGetDeviceProcAddr gdpa, uint32_t queue_family, const VkSwapchainCreateInfoKHR *ci) {
    VkDevice dev = g.dev;
#define DEV(name) PFN_##name name = (PFN_##name)gdpa(dev, #name)
    DEV(vkGetSwapchainImagesKHR); DEV(vkCreateCommandPool); DEV(vkAllocateCommandBuffers); DEV(vkCreateRenderPass); DEV(vkCreateImageView);
    DEV(vkCreateFramebuffer); DEV(vkCreateSemaphore); DEV(vkCreateFence);
    g.begin = (PFN_vkBeginCommandBuffer)gdpa(dev, "vkBeginCommandBuffer");
    g.end = (PFN_vkEndCommandBuffer)gdpa(dev, "vkEndCommandBuffer");
    g.begin_pass = (PFN_vkCmdBeginRenderPass)gdpa(dev, "vkCmdBeginRenderPass");
    g.end_pass = (PFN_vkCmdEndRenderPass)gdpa(dev, "vkCmdEndRenderPass");
    g.clear = (PFN_vkCmdClearAttachments)gdpa(dev, "vkCmdClearAttachments");
    g.submit = (PFN_vkQueueSubmit)bg3_vk_slow_function("vkQueueSubmit", gdpa(dev, "vkQueueSubmit"));
    g.wait = (PFN_vkWaitForFences)bg3_vk_slow_function("vkWaitForFences", gdpa(dev, "vkWaitForFences"));
    g.reset = (PFN_vkResetFences)gdpa(dev, "vkResetFences");
    g.status = (PFN_vkGetFenceStatus)bg3_vk_slow_function("vkGetFenceStatus", gdpa(dev, "vkGetFenceStatus"));
    VkImage images[IMAGES];
    uint32_t n = IMAGES;
    if (vkGetSwapchainImagesKHR(dev, g.sc, &n, images)) return 0;
    VkCommandPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = queue_family,
                                  .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT};
    if (vkCreateCommandPool(dev, &pi, NULL, &g.pool)) return 0;
    VkAttachmentDescription at = {.format = ci->imageFormat, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
                                  .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                  .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .initialLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                  .finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR};
    VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1, .pColorAttachments = &ref};
    VkSubpassDependency dep[2] = {
        {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_MEMORY_WRITE_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0},
        {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT, 0}};
    VkRenderPassCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &at,
                                 .subpassCount = 1, .pSubpasses = &sub, .dependencyCount = 2, .pDependencies = dep};
    if (vkCreateRenderPass(dev, &ri, NULL, &g.pass)) return 0;
    g.w = ci->imageExtent.width, g.h = ci->imageExtent.height;
    for (g.images_n = 0; g.images_n < n;) {
        uint32_t i = g.images_n++; // counted first, so that a failure cleans up what there is of it
        VkCommandBufferAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g.pool, .commandBufferCount = 1};
        VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = images[i], .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                    .format = ci->imageFormat, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        VkFramebufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = g.pass, .attachmentCount = 1,
                                      .pAttachments = &g.image[i].view, .width = g.w, .height = g.h, .layers = 1};
        VkSemaphoreCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkFenceCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkAllocateCommandBuffers(dev, &ai, &g.image[i].cb) || vkCreateImageView(dev, &vi, NULL, &g.image[i].view) ||
            vkCreateFramebuffer(dev, &bi, NULL, &g.image[i].fb) || vkCreateSemaphore(dev, &si, NULL, &g.image[i].done) ||
            vkCreateFence(dev, &fi, NULL, &g.image[i].fence)) return 0;
        *(void **)g.image[i].cb = *(void **)dev; // the loader's table, if there is a loader
    }
    return 1;
}
VkImageUsageFlags bg3_fps_usage(void) { return wanted() ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0; }

void bg3_fps_swapchain(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev, uint32_t queue_family, VkSwapchainKHR sc, const VkSwapchainCreateInfoKHR *ci) {
    if (!wanted()) return;
    bg3_fps_destroy_swapchain(gdpa, g.dev, g.sc); // if the game keeps the old one a little longer
    g.dev = dev, g.sc = sc;
    if (create(gdpa, queue_family, ci)) return;
    fprintf(stderr, "[fps] can't draw the frame rate\n");
    bg3_fps_destroy_swapchain(gdpa, dev, sc);
    g.sc = VK_NULL_HANDLE;
}

const VkSemaphore *bg3_fps_present(VkQueue queue, const VkPresentInfoKHR *pi) {
    if (!wanted()) return NULL;
    static int watched;
    if (!watched) watched = 1, os_thread_start(watch, NULL, 0x10000);
    pthread_mutex_lock(&g_lock);
    count_frames();
    pthread_mutex_unlock(&g_lock);
    if (!g.sc || !pi || pi->swapchainCount != 1 || pi->pSwapchains[0] != g.sc || pi->waitSemaphoreCount > 8) return NULL;
    uint32_t i = pi->pImageIndices[0];
    if (i >= g.images_n) return NULL;
    if (g.image[i].busy) {
        if (g.wait(g.dev, 1, &g.image[i].fence, VK_TRUE, 2000000000)) return NULL;
        pthread_mutex_lock(&g_lock);
        for (uint32_t k = 0; k < g_under_way_n; k++)
            if (g_under_way[k] == i) { // the other thread hasn't noticed yet
                for (const uint64_t now = os_monotonic_ns(); k + 1; k--) done(now);
                break;
            }
        g.reset(g.dev, 1, &g.image[i].fence);
        pthread_mutex_unlock(&g_lock);
        g.image[i].busy = 0;
    }
    if ((!g.image[i].recorded || g.image[i].drawn != g_version) && !record(i)) return NULL;
    VkPipelineStageFlags stages[8];
    for (int s = 0; s < 8; s++) stages[s] = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = pi->waitSemaphoreCount, .pWaitSemaphores = pi->pWaitSemaphores,
                       .pWaitDstStageMask = stages, .commandBufferCount = 1, .pCommandBuffers = &g.image[i].cb, .signalSemaphoreCount = 1,
                       .pSignalSemaphores = &g.image[i].done};
    bg3_vk_queue_lock();
    const VkResult sent = g.submit(queue, 1, &si, g.image[i].fence);
    bg3_vk_queue_unlock();
    if (sent) return NULL;
    g.image[i].busy = 1;
    pthread_mutex_lock(&g_lock);
    g_under_way[g_under_way_n++] = i; // there is room: each image is in it at most once
    pthread_mutex_unlock(&g_lock);
    return &g.image[i].done;
}
