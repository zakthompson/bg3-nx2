// On the console the game takes three queues: one for the picture and two for what it loads. With this it sees only one, so
// that all is done in order. It was meant to end the long frames, but didn't: 2.4% of the frames took over 45 ms with it (log
// 23), against 0.9% without (log 24). Uploads do go together with long frames, but for another reason: see vk_wait.c. So it is
// off, except for merging uploads (vk_queue.c), which handles the first queue only. BG3_ONE_QUEUE=1 or 0 decides otherwise.
#include "vk_one_queue.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MOST = 16 };
static PFN_vkGetPhysicalDeviceQueueFamilyProperties g_list;
static PFN_vkGetPhysicalDeviceQueueFamilyProperties2 g_list2;

static int enough(const VkQueueFamilyProperties *p) {
    const VkQueueFlags all = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    return p->queueCount && (p->queueFlags & all) == all;
}
static void tell(uint32_t n, const VkQueueFamilyProperties *p, int one) {
    static int told;
    if (__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED)) return;
    for (uint32_t i = 0; i < n; i++) fprintf(stderr, "[queue] family %u: %u queues, flags 0x%x\n", i, p[i].queueCount, p[i].queueFlags);
    fprintf(stderr, "[queue] the game sees %s\n", one ? "one queue" : "all of them");
}
// Whether the first family can do everything; if not, the game had better see them all.
static int first(VkPhysicalDevice d) {
    VkQueueFamilyProperties p[MOST];
    uint32_t n = MOST;
    memset(p, 0, sizeof p);
    if (g_list) g_list(d, &n, p);
    else {
        VkQueueFamilyProperties2 q[MOST];
        for (int i = 0; i < MOST; i++) q[i] = (VkQueueFamilyProperties2){.sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2};
        g_list2(d, &n, q);
        for (uint32_t i = 0; i < n; i++) p[i] = q[i].queueFamilyProperties;
    }
    const int one = n && enough(&p[0]);
    tell(n, p, one);
    return one;
}
static VKAPI_ATTR void VKAPI_CALL list(VkPhysicalDevice d, uint32_t *n, VkQueueFamilyProperties *p) {
    if (!first(d)) g_list(d, n, p);
    else if (!p) *n = 1;
    else if (*n) *n = 1, g_list(d, n, p), p->queueCount = 1;
}
static VKAPI_ATTR void VKAPI_CALL list2(VkPhysicalDevice d, uint32_t *n, VkQueueFamilyProperties2 *p) {
    if (!first(d)) g_list2(d, n, p);
    else if (!p) *n = 1;
    else if (*n) *n = 1, g_list2(d, n, p), p->queueFamilyProperties.queueCount = 1;
}
PFN_vkVoidFunction bg3_vk_one_queue(const char *name, PFN_vkVoidFunction driver) {
    static const char v1[] = "vkGetPhysicalDeviceQueueFamilyProperties";
    if (!driver || strncmp(name, v1, sizeof v1 - 1)) return driver;
    const char *e = getenv("BG3_ONE_QUEUE");
    if (!e) e = getenv("BG3_MERGE_UPLOADS");
    if (!e || !atoi(e)) return driver;
    const char *rest = name + sizeof v1 - 1;
    if (!*rest) return g_list = (PFN_vkGetPhysicalDeviceQueueFamilyProperties)driver, (PFN_vkVoidFunction)list;
    if (!strcmp(rest, "2") || !strcmp(rest, "2KHR")) return g_list2 = (PFN_vkGetPhysicalDeviceQueueFamilyProperties2)driver, (PFN_vkVoidFunction)list2;
    return driver;
}
