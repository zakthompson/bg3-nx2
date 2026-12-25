// The game sees one queue if the first family can do everything, else all of them.
#include "../runtime/src/vk_one_queue.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static VkQueueFamilyProperties g_family[3];
static VKAPI_ATTR void VKAPI_CALL theirs(VkPhysicalDevice d, uint32_t *n, VkQueueFamilyProperties *p) {
    (void)d;
    if (!p) { *n = 3; return; }
    if (*n > 3) *n = 3;
    for (uint32_t i = 0; i < *n; i++) p[i] = g_family[i];
}
static VKAPI_ATTR void VKAPI_CALL theirs2(VkPhysicalDevice d, uint32_t *n, VkQueueFamilyProperties2 *p) {
    (void)d;
    if (!p) { *n = 3; return; }
    if (*n > 3) *n = 3;
    for (uint32_t i = 0; i < *n; i++) p[i].queueFamilyProperties = g_family[i];
}
static void check(uint32_t families, uint32_t queues) {
    PFN_vkGetPhysicalDeviceQueueFamilyProperties a = (PFN_vkGetPhysicalDeviceQueueFamilyProperties)bg3_vk_one_queue("vkGetPhysicalDeviceQueueFamilyProperties", (PFN_vkVoidFunction)theirs);
    PFN_vkGetPhysicalDeviceQueueFamilyProperties2 b = (PFN_vkGetPhysicalDeviceQueueFamilyProperties2)bg3_vk_one_queue("vkGetPhysicalDeviceQueueFamilyProperties2KHR", (PFN_vkVoidFunction)theirs2);
    for (uint32_t room = 0; room < 5; room++) {
        VkQueueFamilyProperties p[5] = {0};
        VkQueueFamilyProperties2 q[5] = {0};
        uint32_t n = 99, m = 99;
        a(NULL, &n, NULL), b(NULL, &m, NULL);
        assert(n == families && m == families);
        n = m = room;
        a(NULL, &n, p), b(NULL, &m, q);
        const uint32_t want = room < families ? room : families;
        assert(n == want && m == want);
        if (want) assert(p[0].queueCount == queues && q[0].queueFamilyProperties.queueCount == queues && p[0].timestampValidBits == 64);
        assert(!p[want].queueCount && !q[want].queueFamilyProperties.queueCount);
    }
}
int main(void) {
    const VkQueueFlags all = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
    g_family[0] = (VkQueueFamilyProperties){.queueFlags = all, .queueCount = 4, .timestampValidBits = 64};
    g_family[1] = (VkQueueFamilyProperties){.queueFlags = VK_QUEUE_COMPUTE_BIT, .queueCount = 2};
    g_family[2] = (VkQueueFamilyProperties){.queueFlags = VK_QUEUE_TRANSFER_BIT, .queueCount = 1};
    check(3, 4); // off unless somebody asks for it
    setenv("BG3_MERGE_UPLOADS", "1", 1);
    check(1, 1);
    g_family[0].queueFlags = VK_QUEUE_TRANSFER_BIT;
    check(3, 4);
    assert(bg3_vk_one_queue("vkQueueSubmit", (PFN_vkVoidFunction)theirs) == (PFN_vkVoidFunction)theirs);
    setenv("BG3_ONE_QUEUE", "0", 1);
    g_family[0].queueFlags = all;
    check(3, 4);
    puts("ok");
}
