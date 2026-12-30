// Arm's upscaler and FSR 3.1 on the real graphics chip (the Mac's): an even picture must come out as bright as it went in, also with a point far
// brighter than the rest and with every exposure. Both worked out a mean brightness in 16 bits; more than fits made the picture black for seconds.
#include "../runtime/src/upscale.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <unistd.h>
#include <vector>
extern "C" void bg3_vulkan_by_name(VkInstance, PFN_vkGetInstanceProcAddr);
#define NEED(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); exit(2); } } while (0)
#define F(name) name = (PFN_vk##name)of(inst, "vk" #name)
static PFN_vkGetInstanceProcAddr of;
static VkInstance inst; static VkPhysicalDevice phys; static VkDevice dev; static VkQueue queue; static VkCommandBuffer cb;
static PFN_vkCreateImage CreateImage; static PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements; static PFN_vkAllocateMemory AllocateMemory; static PFN_vkBindImageMemory BindImageMemory;
static PFN_vkCreateBuffer CreateBuffer; static PFN_vkGetBufferMemoryRequirements GetBufferMemoryRequirements; static PFN_vkBindBufferMemory BindBufferMemory; static PFN_vkMapMemory MapMemory;
static PFN_vkCmdPipelineBarrier CmdPipelineBarrier; static PFN_vkCmdClearColorImage CmdClearColorImage; static PFN_vkCmdClearDepthStencilImage CmdClearDepthStencilImage;
static PFN_vkCmdCopyBufferToImage CmdCopyBufferToImage; static PFN_vkCmdCopyImageToBuffer CmdCopyImageToBuffer; static PFN_vkBeginCommandBuffer BeginCommandBuffer;
static PFN_vkEndCommandBuffer EndCommandBuffer; static PFN_vkQueueSubmit QueueSubmit; static PFN_vkQueueWaitIdle QueueWaitIdle;
static VkPhysicalDeviceMemoryProperties memory;
static VkDeviceMemory room(const VkMemoryRequirements &r, VkMemoryPropertyFlags want) {
    VkMemoryAllocateInfo a = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; a.allocationSize = r.size;
    for (a.memoryTypeIndex = 0; a.memoryTypeIndex < memory.memoryTypeCount; a.memoryTypeIndex++)
        if (r.memoryTypeBits >> a.memoryTypeIndex & 1 && (memory.memoryTypes[a.memoryTypeIndex].propertyFlags & want) == want) break;
    VkDeviceMemory m; NEED(!AllocateMemory(dev, &a, nullptr, &m)); return m;
}
static Bg3Picture image(VkFormat f, uint32_t w, uint32_t h, VkImageUsageFlags u) {
    VkImageCreateInfo c = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    c.imageType = VK_IMAGE_TYPE_2D, c.format = f, c.extent = {w, h, 1}, c.mipLevels = c.arrayLayers = 1, c.samples = VK_SAMPLE_COUNT_1_BIT, c.usage = u | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    Bg3Picture p = {VK_NULL_HANDLE, f, w, h}; VkMemoryRequirements r;
    NEED(!CreateImage(dev, &c, nullptr, &p.image)); GetImageMemoryRequirements(dev, p.image, &r); NEED(!BindImageMemory(dev, p.image, room(r, 0), 0)); return p;
}
static void barrier(VkImage i, int depth, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, b.oldLayout = from, b.newLayout = to, b.image = i, b.subresourceRange = {depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}
static float half(uint16_t h) { const int e = h >> 10 & 31, m = h & 1023; const float v = e == 31 ? (m ? NAN : INFINITY) : e ? ldexpf(1 + m / 1024.f, e - 15) : ldexpf(m / 1024.f, -14); return h >> 15 ? -v : v; }
int main(int argc, char **argv) {
    const char *which = argc > 1 ? argv[1] : "asr"; const int show = argc > 2;
    void *lib = dlopen(getenv("BG3_MOLTENVK"), RTLD_NOW); NEED(lib); of = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO}; app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ic = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ic.pApplicationInfo = &app;
    NEED(!((PFN_vkCreateInstance)of(nullptr, "vkCreateInstance"))(&ic, nullptr, &inst));
    uint32_t n = 1; ((PFN_vkEnumeratePhysicalDevices)of(inst, "vkEnumeratePhysicalDevices"))(inst, &n, &phys); NEED(n && phys);
    ((PFN_vkGetPhysicalDeviceMemoryProperties)of(inst, "vkGetPhysicalDeviceMemoryProperties"))(phys, &memory);
    const float one = 1; VkDeviceQueueCreateInfo qc = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qc.queueCount = 1, qc.pQueuePriorities = &one;
    VkPhysicalDeviceVulkan12Features v12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES}; VkPhysicalDeviceVulkan13Features v13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, &v12};
    VkPhysicalDeviceFeatures2 all = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v13}; ((PFN_vkGetPhysicalDeviceFeatures2)of(inst, "vkGetPhysicalDeviceFeatures2"))(phys, &all);
    VkDeviceCreateInfo dc = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &all}; dc.queueCreateInfoCount = 1, dc.pQueueCreateInfos = &qc;
    NEED(!((PFN_vkCreateDevice)of(inst, "vkCreateDevice"))(phys, &dc, nullptr, &dev)); ((PFN_vkGetDeviceQueue)of(inst, "vkGetDeviceQueue"))(dev, 0, 0, &queue);
    F(CreateImage), F(GetImageMemoryRequirements), F(AllocateMemory), F(BindImageMemory), F(CreateBuffer), F(GetBufferMemoryRequirements), F(BindBufferMemory), F(MapMemory), F(CmdPipelineBarrier), F(CmdClearColorImage);
    F(CmdClearDepthStencilImage), F(CmdCopyBufferToImage), F(CmdCopyImageToBuffer), F(BeginCommandBuffer), F(EndCommandBuffer), F(QueueSubmit), F(QueueWaitIdle);
    VkCommandPoolCreateInfo pc = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pc.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; VkCommandPool pool;
    NEED(!((PFN_vkCreateCommandPool)of(inst, "vkCreateCommandPool"))(dev, &pc, nullptr, &pool));
    VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ca.commandPool = pool, ca.commandBufferCount = 1;
    NEED(!((PFN_vkAllocateCommandBuffers)of(inst, "vkAllocateCommandBuffers"))(dev, &ca, &cb));
    bg3_vulkan_by_name(inst, of);
    const uint32_t w = 853, h = 480, W = 1280, H = 720;
    const Bg3Picture colour = image(VK_FORMAT_R16G16B16A16_SFLOAT, w, h, 0), depth = image(VK_FORMAT_D32_SFLOAT, w, h, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT), motion = image(VK_FORMAT_R16G16_SFLOAT, w, h, 0),
                     mask = image(VK_FORMAT_R8_UNORM, w, h, 0), output = image(VK_FORMAT_R16G16B16A16_SFLOAT, W, H, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    VkBufferCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bc.size = W * H * 8 + 64, bc.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer buffer; VkMemoryRequirements r; NEED(!CreateBuffer(dev, &bc, nullptr, &buffer)); GetBufferMemoryRequirements(dev, buffer, &r);
    VkDeviceMemory bm = room(r, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT); NEED(!BindBufferMemory(dev, buffer, bm, 0)); uint8_t *map; NEED(!MapMemory(dev, bm, 0, VK_WHOLE_SIZE, 0, (void **)&map));
    struct Part { const char *what; int frames; float exposure, point, light = 0.3f; } parts[] = {{"even", 40, 1, 0}, {"a point of 60000", 20, 1, 60000}, {"even again", 20, 1, 0}, {"exposure 0.1, a point of 20000", 20, 0.1f, 20000},
        {"exposure 0.01", 30, 0.01f, 0}, {"exposure 0.0003", 60, 0.0003f, 0}, {"exposure 0.0003, a point of 200", 20, 0.0003f, 200}, {"exposure 1", 40, 1, 0}, {"exposure 30", 40, 30, 0}, {"three times less", 40, 10, 0}, {"three times more", 40, 30, 0}, {"exposure 0.00001", 40, 0.00001f, 0}, {"none", 20, 0, 0}, // the game always says 1, and its pictures get brighter and darker, at a cut from one frame to the next
        {"as at the start", 40, 1, 0}, {"light of 30", 40, 1, 0, 30}, {"from 30 to 0.3", 40, 1, 0}, {"light of 2000", 40, 1, 0, 2000}, {"from 2000 to 0.3", 40, 1, 0}, {"from 0.3 to 0.01", 40, 1, 0, 0.01f}, {"from 0.01 to 3", 40, 1, 0, 3}};
    int bad = 0, at = 0;
    for (const Part &p : parts) {
        float least = 1e9f, most = -1e9f; int wrong = 0;
        for (int k = 0; k < p.frames; k++, at++) {
            VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; NEED(!BeginCommandBuffer(cb, &bi));
            const VkImageLayout U = VK_IMAGE_LAYOUT_UNDEFINED, G = VK_IMAGE_LAYOUT_GENERAL, R = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; const VkImageSubresourceRange c = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}, z = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
            for (const Bg3Picture *i : {&colour, &motion, &mask, &output}) barrier(i->image, 0, U, G);
            barrier(depth.image, 1, U, G);
            const VkClearColorValue even = {{p.light, p.light, p.light, 1}}, none = {}; const VkClearDepthStencilValue far = {0.01f, 0};
            CmdClearColorImage(cb, colour.image, G, &even, 1, &c), CmdClearColorImage(cb, motion.image, G, &none, 1, &c), CmdClearColorImage(cb, mask.image, G, &none, 1, &c), CmdClearColorImage(cb, output.image, G, &none, 1, &c), CmdClearDepthStencilImage(cb, depth.image, G, &far, 1, &z);
            if (p.point > 0) { // 2 by 2
                const float v = p.point; const int e = ilogbf(v); const uint16_t hv = (uint16_t)((e + 15) << 10 | (int)((ldexpf(v, -e) - 1) * 1024)); uint16_t *q = (uint16_t *)(map + W * H * 8);
                for (int i = 0; i < 16; i++) q[i] = i % 4 == 3 ? 0x3c00 : hv;
                VkBufferImageCopy b = {}; b.bufferOffset = W * H * 8, b.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, b.imageOffset = {400, 200, 0}, b.imageExtent = {2, 2, 1};
                barrier(colour.image, 0, G, G), CmdCopyBufferToImage(cb, buffer, colour.image, G, 1, &b);
            }
            for (const Bg3Picture *i : {&colour, &motion, &mask}) barrier(i->image, 0, G, R);
            barrier(depth.image, 1, G, R);
            Bg3Frame f = {}; f.cb = cb, f.colour = colour, f.depth = depth, f.motion = motion, f.reactive = mask, f.composition = mask, f.output = output, f.wide = w, f.high = h, f.to_wide = W, f.to_high = H;
            f.jitter[0] = (at % 4) / 4.f - 0.375f, f.jitter[1] = (at % 3) / 3.f - 0.333f, f.motion_scale[0] = -1, f.motion_scale[1] = -1, f.near = 0.1f, f.far = 40000, f.angle = 0.838f, f.ms = 33.3f, f.exposure = p.exposure, f.sharp = 0, f.reset = !at;
            const PFN_vkGetDeviceProcAddr od = (PFN_vkGetDeviceProcAddr)of(inst, "vkGetDeviceProcAddr");
            NEED(!strcmp(which, "asr") ? bg3_asr_run(&f, phys, dev, od) : bg3_fsr3_run(&f, phys, dev, od));
            barrier(output.image, 0, G, G);
            VkBufferImageCopy o = {}; o.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, o.imageExtent = {W, H, 1}; CmdCopyImageToBuffer(cb, output.image, G, buffer, 1, &o);
            NEED(!EndCommandBuffer(cb)); VkSubmitInfo s = {VK_STRUCTURE_TYPE_SUBMIT_INFO}; s.commandBufferCount = 1, s.pCommandBuffers = &cb; NEED(!QueueSubmit(queue, 1, &s, VK_NULL_HANDLE)); NEED(!QueueWaitIdle(queue));
            float sum = 0; int many = 0; const uint16_t *q = (const uint16_t *)map; // away from the point and the edges
            for (uint32_t y = 450; y < 700; y += 10) for (uint32_t x = 40; x < 1240; x += 40) sum += half(q[(y * W + x) * 4]), many++;
            const float mean = sum / (float)many / p.light * 0.3f; // as if all had the light of 0.3
            if (show) printf(" %.3f", mean);
            if (mean < least || mean != mean) least = mean; if (mean > most) most = mean;
            wrong += !(mean > 0.27f && mean < 0.33f);
        }
        printf("%s%s, %s: %.3f to %.3f%s\n", show ? "\n" : "", which, p.what, least, most, wrong ? "  WRONG" : ""); if (wrong) printf("   %d of %d frames\n", wrong, p.frames), bad++;
    }
    printf("upscale_picture %s: %s\n", which, bad ? "FAILED" : "ok");
    fflush(stdout); _exit(bad != 0); // the library's own ends aren't tried
}
