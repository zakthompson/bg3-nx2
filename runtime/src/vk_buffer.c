// Held at 30 frames per second, a frame that takes 38 ms is seen, even if the ones before it took 25: the pacer in vk_bridge.c lets the
// game sleep, and starts its clock again after a late frame. With a finished picture waiting, the late one isn't seen.
//
//   BG3_BUFFER=<1..3>     with BG3_FPS_CAP: so many finished pictures may wait. The system shows each for as long as the rate says, and
//                         the game waits only when no picture is free. Each costs one frame of delay between a button and the screen.
//                         1 needs no more memory than before. BG3_AB=buffer:<seconds> takes turns with the pacer.
//   BG3_SHOWN_LOG=1       how long each picture really stayed on the screen, from the system (VK_KHR_present_wait)
#include "vk_buffer.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int number(const char *name, int most) {
    const char *e = getenv(name);
    const int v = e ? atoi(e) : 0;
    return v < 0 ? 0 : v > most ? most : v;
}
static int pictures(void) {
    static int v = -1;
    if (v < 0) v = number("BG3_BUFFER", 3);
    return v;
}
uint32_t bg3_buffer_images(uint32_t asked) { // one on the screen, those that wait, and the one being drawn
    const uint32_t need = pictures() ? (uint32_t)pictures() + 2 : 0;
    return asked > need ? asked : need;
}
int bg3_buffer_holds(int cap) {
    static int now, refused;
    const int want = !refused && pictures() && cap > 0 && cap < 60 && !bg3_ab_off("buffer") ? cap : 0;
    if (want != now) {
        refused = plat_vk_frame_rate(want ? want : 60);
        static int said;
        if (!said++) fprintf(stderr, "[buffer] the screen shows %d per second, up to %d finished pictures wait: %s\n", want, pictures(), refused ? "refused" : "yes");
        now = refused ? 0 : want;
    }
    return now != 0;
}

// ---- How long each picture stays on the screen
enum { WAITING = 16 };
static struct {
    VkDevice dev;
    VkSwapchainKHR sc;
    PFN_vkWaitForPresentKHR wait;
    uint64_t ids[WAITING], in, out; // handed over, and seen on the screen
    int side[WAITING];
    int can, runs;
} g;
static pthread_mutex_t g_shown = PTHREAD_MUTEX_INITIALIZER; // held while waiting, so the chain can't go away meanwhile
typedef struct { unsigned n, brief, late, later; double sum; } Tally;
static Tally g_tally[2];

static void seen(uint64_t now, int side) { // the next picture is on the screen
    static uint64_t before;
    static char line[700];
    static int n, count;
    const double ms = before ? (double)(now - before) / 1e6 : 0;
    before = now;
    if (!ms) return;
    Tally *t = &g_tally[side];
    t->n++, t->sum += ms, t->brief += ms < 28, t->late += ms > 39, t->later += ms > 56; // two refreshes are 33.3 ms, three 50, four 66.7
    n += snprintf(line + n, sizeof line - (size_t)n, " %u", (unsigned)(ms > 9999 ? 99990 : ms * 10));
    if (++count % 100) return;
    fprintf(stderr, "[shown] to %d:%s\n", count, line);
    n = 0;
    if (count % 1000) return;
    for (int s = 0; s < 2; s++)
        if (g_tally[s].n) fprintf(stderr, "[shown] %s: %u pictures, mean %.2f ms; under 28 ms %.2f%%, over 39 ms %.2f%%, over 56 ms %.2f%%\n", s ? "off" : "on ", g_tally[s].n,
                                  g_tally[s].sum / g_tally[s].n, 100. * g_tally[s].brief / g_tally[s].n, 100. * g_tally[s].late / g_tally[s].n, 100. * g_tally[s].later / g_tally[s].n);
}
static void watch(void *unused) {
    (void)unused;
    os_thread_name("shown"), os_thread_ahead(); // it only sleeps and looks at the clock
    for (;;) {
        pthread_mutex_lock(&g_shown);
        int got = 0;
        if (g.sc && g.out < __atomic_load_n(&g.in, __ATOMIC_ACQUIRE)) {
            const VkResult r = g.wait(g.dev, g.sc, g.ids[g.out % WAITING], 50000000);
            if (r != VK_TIMEOUT) got = 1, g.out++;
            if (r >= 0 && r != VK_TIMEOUT) seen(os_monotonic_ns(), g.side[(g.out - 1) % WAITING]);
        }
        pthread_mutex_unlock(&g_shown);
        if (!got) os_sleep_ns(500000);
    }
}
uint32_t bg3_shown_device(PFN_vkGetInstanceProcAddr gipa, VkInstance instance, VkPhysicalDevice pd, const char **exts, uint32_t n, uint32_t room, const void **next) {
    static VkPhysicalDevicePresentWaitFeaturesKHR waits = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR};
    static VkPhysicalDevicePresentIdFeaturesKHR ids = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR};
    if (!number("BG3_SHOWN_LOG", 1)) return n;
    PFN_vkGetPhysicalDeviceFeatures2 features = (PFN_vkGetPhysicalDeviceFeatures2)gipa(instance, "vkGetPhysicalDeviceFeatures2");
    ids.pNext = &waits, waits.pNext = NULL;
    VkPhysicalDeviceFeatures2 all = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &ids};
    if (features) features(pd, &all);
    g.can = ids.presentId && waits.presentWait && n + 2 <= room;
    for (const VkBaseInStructure *s = *next; s; s = s->pNext) if (s->sType == ids.sType || s->sType == waits.sType) g.can = 0; // the game asks for it itself: leave it alone
    fprintf(stderr, "[shown] the system %s when a picture is on the screen\n", g.can ? "tells" : "can't tell");
    if (!g.can) return n;
    waits.pNext = (void *)(uintptr_t)*next, *next = &ids;
    exts[n++] = "VK_KHR_present_id", exts[n++] = "VK_KHR_present_wait";
    return n;
}
void bg3_shown_swapchain(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev, VkSwapchainKHR sc) {
    if (!g.can) return;
    pthread_mutex_lock(&g_shown);
    g.dev = dev, g.out = g.in;
    g.wait = (PFN_vkWaitForPresentKHR)gdpa(dev, "vkWaitForPresentKHR");
    g.sc = g.wait ? sc : VK_NULL_HANDLE;
    pthread_mutex_unlock(&g_shown);
    if (g.sc && !g.runs) g.runs = !os_thread_start(watch, NULL, 0x10000);
}
void bg3_shown_destroy(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev, VkSwapchainKHR sc) { if (g.can && sc == g.sc) bg3_shown_swapchain(gdpa, dev, VK_NULL_HANDLE); }
const VkPresentInfoKHR *bg3_shown_present(const VkPresentInfoKHR *pi) {
    static VkPresentIdKHR id;
    static uint64_t value;
    static VkPresentInfoKHR with;
    if (!g.sc || !pi || pi->swapchainCount != 1 || pi->pSwapchains[0] != g.sc) return pi;
    const uint64_t in = g.in;
    if (in - __atomic_load_n(&g.out, __ATOMIC_ACQUIRE) >= WAITING) return pi;
    value = in + 1; // ids only grow
    id = (VkPresentIdKHR){.sType = VK_STRUCTURE_TYPE_PRESENT_ID_KHR, .pNext = pi->pNext, .swapchainCount = 1, .pPresentIds = &value};
    with = *pi, with.pNext = &id;
    g.ids[in % WAITING] = value, g.side[in % WAITING] = bg3_ab_off("buffer") ? 1 : 0;
    __atomic_store_n(&g.in, in + 1, __ATOMIC_RELEASE);
    return &with;
}
