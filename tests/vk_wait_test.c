// Waiting by asking gives the same answers as vkWaitForFences; and with the model of the console's driver, a thread that waits
// for an upload holds up the one that draws, unless it waits this way.
#include "../runtime/src/vk_wait.c"
#include "../runtime/src/vk_slow.c"
#include <assert.h>
#include <stdio.h>

volatile uint64_t bg3_played_from = 1;
static uint64_t g_at[4]; // when each fence is signalled; 0: broken
static VKAPI_ATTR VkResult VKAPI_CALL state(VkDevice d, VkFence f) {
    (void)d;
    const uint64_t t = g_at[(uintptr_t)f - 1];
    return !t ? VK_ERROR_DEVICE_LOST : os_monotonic_ns() >= t ? VK_SUCCESS : VK_NOT_READY;
}
static double wait_ms(uint32_t n, VkBool32 all, uint64_t timeout, VkResult want) {
    const VkFence f[4] = {(VkFence)1, (VkFence)2, (VkFence)3, (VkFence)4};
    const uint64_t t0 = os_monotonic_ns();
    assert(bg3_vk_wait(state, NULL, n, f, all, timeout) == want);
    return (double)(os_monotonic_ns() - t0) / 1e6;
}
static VKAPI_ATTR VkResult VKAPI_CALL sent(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence f) { (void)q, (void)n, (void)s, (void)f; return VK_SUCCESS; }
static VKAPI_ATTR VkResult VKAPI_CALL waited(VkDevice d, uint32_t n, const VkFence *f, VkBool32 all, uint64_t t) { (void)d, (void)n, (void)f, (void)all, (void)t; return VK_SUCCESS; }
static VKAPI_ATTR VkResult VKAPI_CALL signalled(VkDevice d, VkFence f) { (void)d, (void)f; return VK_SUCCESS; }
static PFN_vkQueueSubmit submit;
static PFN_vkWaitForFences wait_driver;
static PFN_vkGetFenceStatus status;
static int g_ask;
static void send(uint32_t buffers, uintptr_t fence) {
    const VkSubmitInfo s = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = buffers};
    assert(!submit(NULL, 1, &s, (VkFence)fence));
}
static void *upload(void *none) {
    const VkFence f = (VkFence)100;
    assert(!(g_ask ? bg3_vk_wait(status, NULL, 1, &f, VK_TRUE, UINT64_MAX) : wait_driver(NULL, 1, &f, VK_TRUE, UINT64_MAX)));
    return none;
}
static double draws_ms(int ask) { // how long the drawing thread needs for a place, with an upload behind three pictures
    g_ask = ask;
    const VkFence last = (VkFence)3;
    const uint64_t t0 = os_monotonic_ns();
    for (uintptr_t i = 1; i <= 3; i++) send(30, i);
    send(1, 100);
    pthread_t t;
    pthread_create(&t, NULL, upload, NULL);
    os_sleep_ns(5000000);
    send(30, 4);
    const double ms = (double)(os_monotonic_ns() - t0) / 1e6;
    pthread_join(t, NULL);
    const VkFence all[2] = {last, (VkFence)4};
    assert(!wait_driver(NULL, 2, all, VK_TRUE, UINT64_MAX));
    return ms;
}
int main(void) {
    const uint64_t now = os_monotonic_ns();
    g_at[0] = now, g_at[1] = now + 20000000, g_at[2] = now + 40000000, g_at[3] = now + 10000000000ull;
    assert(wait_ms(4, VK_FALSE, UINT64_MAX, VK_SUCCESS) < 15);
    assert(wait_ms(4, VK_TRUE, 0, VK_TIMEOUT) < 15);
    double ms = wait_ms(2, VK_TRUE, UINT64_MAX, VK_SUCCESS);
    assert(ms > 10 && ms < 200);
    ms = wait_ms(4, VK_TRUE, 50000000, VK_TIMEOUT);
    assert(ms >= 50 && ms < 250);
    g_at[2] = 0;
    wait_ms(3, VK_TRUE, UINT64_MAX, VK_ERROR_DEVICE_LOST);

    setenv("BG3_SLOW_CHIP", "4:40", 1);
    submit = (PFN_vkQueueSubmit)bg3_vk_slow_function("vkQueueSubmit", (PFN_vkVoidFunction)sent);
    wait_driver = (PFN_vkWaitForFences)bg3_vk_slow_function("vkWaitForFences", (PFN_vkVoidFunction)waited);
    status = (PFN_vkGetFenceStatus)bg3_vk_slow_function("vkGetFenceStatus", (PFN_vkVoidFunction)signalled);
    double driver = 0, ask = 0;
    for (int i = 0; i < 5 && !(driver > ask + 30 && ask > 35); i++) driver = draws_ms(0), ask = draws_ms(1); // a busy Mac is late at times
    if (!(driver > ask + 30 && ask > 35)) return printf("a place after %.0f ms, %.0f with the driver's own wait\n", ask, driver), 1;
    printf("ok; a place after %.0f ms, %.0f with the driver's own wait\n", ask, driver);
}
