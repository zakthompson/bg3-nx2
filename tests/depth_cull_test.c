// depth_cull.c: which images lose the usage, and that a copy into one of them is noticed
#include "../runtime/src/depth_cull.c"
#include <assert.h>
static VkImageUsageFlags g_got;
static uint64_t g_next = 0x1000;
static VKAPI_ATTR VkResult VKAPI_CALL make(VkDevice d, const VkImageCreateInfo *in, const VkAllocationCallbacks *a, VkImage *out) { (void)d, (void)a, g_got = in->usage; *out = (VkImage)(g_next += 16); return VK_SUCCESS; }
static int g_calls;
static VKAPI_ATTR void VKAPI_CALL gone(VkDevice d, VkImage i, const VkAllocationCallbacks *a) { (void)d, (void)i, (void)a, g_calls++; }
static VKAPI_ATTR void VKAPI_CALL copied(VkCommandBuffer cb, VkImage s, VkImageLayout sl, VkImage t, VkImageLayout tl, uint32_t n, const VkImageCopy *r) { (void)cb, (void)s, (void)sl, (void)t, (void)tl, (void)n, (void)r, g_calls++; }
static int kept(void) { int n = 0; for (int i = 0; i < IMAGES; i++) n += g_image[i] != 0; return n; }
int main(void) {
    setenv("BG3_DEPTH_CULL", "1", 1);
    PFN_vkCreateImage c = (PFN_vkCreateImage)bg3_depth_cull_function("vkCreateImage", (PFN_vkVoidFunction)make);
    PFN_vkDestroyImage d = (PFN_vkDestroyImage)bg3_depth_cull_function("vkDestroyImage", (PFN_vkVoidFunction)gone);
    PFN_vkCmdCopyImage p = (PFN_vkCmdCopyImage)bg3_depth_cull_function("vkCmdCopyImage", (PFN_vkVoidFunction)copied);
    assert(bg3_depth_cull_function("vkCmdDraw", (PFN_vkVoidFunction)gone) == (PFN_vkVoidFunction)gone && !bg3_depth_cull_function("vkCreateImage", NULL));
    VkImageCreateInfo i = {.format = VK_FORMAT_D24_UNORM_S8_UINT, .usage = 0x27, .arrayLayers = 1, .mipLevels = 1, .extent = {853, 480, 1}};
    VkImage a, b;
    c(NULL, &i, NULL, &a); assert(g_got == 0x25 && i.usage == 0x27 && kept() == 1);
    i.arrayLayers = 2, c(NULL, &i, NULL, &b); assert(g_got == 0x27 && kept() == 1); // shadow maps of several layers
    i.arrayLayers = 1, i.format = VK_FORMAT_B10G11R11_UFLOAT_PACK32, i.usage = 0x17, c(NULL, &i, NULL, &b); assert(g_got == 0x17 && kept() == 1); // colours
    p(NULL, b, 0, a, 0, 0, NULL), p(NULL, a, 0, b, 0, 0, NULL); assert(g_calls == 2);
    d(NULL, b, NULL); assert(kept() == 1);
    d(NULL, a, NULL); assert(kept() == 0 && g_calls == 4);
    i.format = VK_FORMAT_D32_SFLOAT, i.usage = 0x27;
    for (int k = 0; k < IMAGES; k++) c(NULL, &i, NULL, &a), assert(g_got == 0x25);
    c(NULL, &i, NULL, &a); assert(g_got == 0x27); // no more room to watch it: left as it is
    puts("depth_cull_test: ok");
}
