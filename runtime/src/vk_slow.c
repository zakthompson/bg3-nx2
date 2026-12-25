// The console's driver has eight places for submissions that aren't finished; with all of them taken, vkQueueSubmit waits
// until the oldest is done (native_ctx_flush_locked). The Mac's has no such limit and a much faster graphics chip, so what
// comes of it can't be seen there. With BG3_SLOW_CHIP=<places>:<ms> this pretends: a submission with many command buffers, as
// the game's picture is, takes so many ms, all others 0.3, one after the other; and a fence isn't signalled before that.
#include "vk_slow.h"
#include "../../platform/os/os.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

enum { FENCES = 4096, MOST = 64, MANY = 10 };
static struct { VkFence fence; uint64_t done; } g_fence[FENCES];
static uint64_t g_done[MOST], g_n; // when the last submissions are done
static uint32_t g_places;
static uint64_t g_picture_ns;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER, g_queue = PTHREAD_MUTEX_INITIALIZER;
static PFN_vkQueueSubmit g_submit;
static PFN_vkQueueSubmit2 g_submit2;
static PFN_vkWaitForFences g_wait;
static PFN_vkGetFenceStatus g_status;

int bg3_vk_slow_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("BG3_SLOW_CHIP"), *ms = e ? strchr(e, ':') : NULL;
        g_places = e ? (uint32_t)atoi(e) : 0, g_picture_ns = ms ? (uint64_t)(atof(ms + 1) * 1e6) : 27000000;
        on = g_places > 0 && g_places <= MOST;
    }
    return on;
}
static uint64_t *of(VkFence f) { // with the lock; there are always free ones
    uint32_t i = (uint32_t)(((uint64_t)f >> 4) * 2654435761u) % FENCES;
    while (g_fence[i].fence && g_fence[i].fence != f) i = (i + 1) % FENCES;
    g_fence[i].fence = f;
    return &g_fence[i].done;
}
static void sleep_until(uint64_t t) {
    for (uint64_t now; (now = os_monotonic_ns()) < t;) os_sleep_ns(t - now);
}
static void place(uint32_t buffers, VkFence f) { // with the queue, as in the driver
    pthread_mutex_lock(&g_lock);
    const uint64_t oldest = g_n >= g_places ? g_done[(g_n - g_places) % MOST] : 0;
    pthread_mutex_unlock(&g_lock);
    sleep_until(oldest);
    pthread_mutex_lock(&g_lock);
    const uint64_t now = os_monotonic_ns(), last = g_n ? g_done[(g_n - 1) % MOST] : 0;
    const uint64_t done = (last > now ? last : now) + (buffers >= MANY ? g_picture_ns : 300000);
    g_done[g_n++ % MOST] = done;
    if (f) *of(f) = done;
    pthread_mutex_unlock(&g_lock);
}
static VKAPI_ATTR VkResult VKAPI_CALL slow_submit(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence f) {
    pthread_mutex_lock(&g_queue);
    for (uint32_t i = 0; i < n; i++)
        if (s[i].commandBufferCount || s[i].signalSemaphoreCount || f) place(s[i].commandBufferCount, i + 1 == n ? f : VK_NULL_HANDLE);
    const VkResult r = g_submit(q, n, s, f);
    pthread_mutex_unlock(&g_queue);
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL slow_submit2(VkQueue q, uint32_t n, const VkSubmitInfo2 *s, VkFence f) {
    pthread_mutex_lock(&g_queue);
    for (uint32_t i = 0; i < n; i++)
        if (s[i].commandBufferInfoCount || s[i].signalSemaphoreInfoCount || f) place(s[i].commandBufferInfoCount, i + 1 == n ? f : VK_NULL_HANDLE);
    const VkResult r = g_submit2(q, n, s, f);
    pthread_mutex_unlock(&g_queue);
    return r;
}
static uint64_t done_at(VkFence f) {
    pthread_mutex_lock(&g_lock);
    const uint64_t t = *of(f);
    pthread_mutex_unlock(&g_lock);
    return t;
}
static VKAPI_ATTR VkResult VKAPI_CALL slow_wait(VkDevice d, uint32_t n, const VkFence *f, VkBool32 all, uint64_t timeout) {
    const uint64_t t0 = os_monotonic_ns(), end = timeout > UINT64_MAX - t0 ? UINT64_MAX : t0 + timeout;
    const VkResult r = g_wait(d, n, f, all, timeout); // a fence that is still to be submitted has its time after this
    if (r) return r;
    uint64_t t = all ? 0 : UINT64_MAX;
    for (uint32_t i = 0; i < n; i++) {
        const uint64_t x = done_at(f[i]);
        if (all ? x > t : x < t) t = x;
    }
    sleep_until(t < end ? t : end);
    return t <= end ? VK_SUCCESS : VK_TIMEOUT;
}
static VKAPI_ATTR VkResult VKAPI_CALL slow_status(VkDevice d, VkFence f) {
    const VkResult r = g_status(d, f);
    return r == VK_SUCCESS && done_at(f) > os_monotonic_ns() ? VK_NOT_READY : r;
}
PFN_vkVoidFunction bg3_vk_slow_function(const char *name, PFN_vkVoidFunction driver) {
    if (!bg3_vk_slow_on() || !driver) return driver;
    if (!strcmp(name, "vkQueueSubmit")) return g_submit = (PFN_vkQueueSubmit)driver, (PFN_vkVoidFunction)slow_submit;
    if (!strcmp(name, "vkQueueSubmit2") || !strcmp(name, "vkQueueSubmit2KHR")) return g_submit2 = (PFN_vkQueueSubmit2)driver, (PFN_vkVoidFunction)slow_submit2;
    if (!strcmp(name, "vkWaitForFences")) return g_wait = (PFN_vkWaitForFences)driver, (PFN_vkVoidFunction)slow_wait;
    if (!strcmp(name, "vkGetFenceStatus")) return g_status = (PFN_vkGetFenceStatus)driver, (PFN_vkVoidFunction)slow_status;
    return driver;
}
