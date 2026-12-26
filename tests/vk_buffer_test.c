// When the screen holds the rate instead of the pacer, how many pictures that takes, and what is counted.
#include "../runtime/src/vk_buffer.c"
#include <assert.h>

static int g_off, g_rate, g_calls, g_no, g_done;
int bg3_ab_off(const char *name) { return !strcmp(name, "buffer") && g_off; }
int plat_vk_frame_rate(int fps) { return g_calls++, g_rate = fps, g_no ? -1 : 0; }
static VKAPI_ATTR VkResult VKAPI_CALL waits(VkDevice d, VkSwapchainKHR s, uint64_t id, uint64_t ns) {
    (void)d, (void)s, (void)ns;
    static uint64_t last;
    assert(id == last + 1), last = id, g_done++;
    return VK_SUCCESS;
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL finds(VkDevice d, const char *name) { return (void)d, assert(!strcmp(name, "vkWaitForPresentKHR")), (PFN_vkVoidFunction)waits; }
int main(void) {
    setenv("BG3_BUFFER", "2", 1);
    assert(bg3_buffer_images(3) == 4 && bg3_buffer_images(6) == 6);
    assert(!bg3_buffer_holds(60) && !g_calls); // no limit that is worth it
    assert(bg3_buffer_holds(30) && g_rate == 30 && bg3_buffer_holds(30) && g_calls == 1);
    g_off = 1, assert(!bg3_buffer_holds(30) && g_rate == 60 && g_calls == 2);
    g_off = 0, assert(bg3_buffer_holds(30) && g_rate == 30 && g_calls == 3);
    g_off = 1, bg3_buffer_holds(30), g_off = 0, g_no = 1;
    assert(!bg3_buffer_holds(30)); // refused: the pacer goes on, and nobody asks again
    const int calls = g_calls; assert(!bg3_buffer_holds(30) && g_calls == calls);

    const double two = 1e9 / 30, three = 5e7;
    double t = 1e9; seen((uint64_t)t, 0);
    for (int i = 0; i < 97; i++) seen((uint64_t)(t += two), 0);
    seen((uint64_t)(t += three), 0), seen((uint64_t)(t += two / 2), 1), seen((uint64_t)(t += 2 * two), 1);
    assert(g_tally[0].n == 98 && g_tally[0].late == 1 && !g_tally[0].later && !g_tally[0].brief);
    assert(g_tally[1].n == 2 && g_tally[1].late == 1 && g_tally[1].later == 1 && g_tally[1].brief == 1);

    VkSwapchainKHR sc = (VkSwapchainKHR)(uintptr_t)5;
    VkBaseInStructure other = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO};
    VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .pNext = &other, .swapchainCount = 1, .pSwapchains = &sc};
    assert(bg3_shown_present(&pi) == &pi); // not measured
    g.can = 1, bg3_shown_swapchain(finds, NULL, sc);
    for (int i = 0; i < 40; i++) {
        const VkPresentInfoKHR *with = bg3_shown_present(&pi);
        assert(with != &pi && ((const VkBaseInStructure *)with->pNext)->pNext == &other && *((const VkPresentIdKHR *)with->pNext)->pPresentIds == (uint64_t)i + 1);
        for (int k = 0; k < 2000 && __atomic_load_n(&g.out, __ATOMIC_ACQUIRE) <= (uint64_t)i; k++) os_sleep_ns(1000000);
    }
    assert(g_done == 40);
    bg3_shown_destroy(finds, NULL, sc), assert(bg3_shown_present(&pi) == &pi);
    puts("ok");
    return 0;
}
