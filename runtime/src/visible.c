// Which of the things that the G-buffer pass draws can be seen at all. The depth pass before it has drawn the same things, so there a thing
// that is behind others, or outside the picture, leaves no pixel. One frame in 120 gets an occlusion query around each draw; it is read
// four frames later. Only for measuring: BG3_VISIBLE_LOG=1.
#include "visible.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MOST = 4096, EVERY = 120, LATER = 4 };
static VkDevice g_dev;
static VkQueryPool g_pool;
static uint64_t g_triangles[MOST];
static uint32_t g_taken, g_counts, g_frame;
static PFN_vkCmdBeginQuery g_begin;
static PFN_vkCmdEndQuery g_end;
static PFN_vkResetQueryPool g_reset;
static PFN_vkGetQueryPoolResults g_results;

int bg3_visible_wanted(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("BG3_VISIBLE_LOG"); on = e && atoi(e) > 0; }
    return on;
}
void bg3_visible_add(Visible *v, uint64_t triangles, uint64_t pixels) {
    v->draws++, v->triangles += triangles;
    if (!pixels) v->unseen++, v->unseen_triangles += triangles;
}
int bg3_visible_begin(VkCommandBuffer cb, uint64_t triangles) {
    if (!g_pool || !__atomic_load_n(&g_counts, __ATOMIC_ACQUIRE)) return -1;
    const uint32_t i = __atomic_fetch_add(&g_taken, 1, __ATOMIC_RELAXED);
    if (i >= MOST) return -1;
    g_triangles[i] = triangles;
    g_begin(cb, g_pool, i, 0);
    return (int)i;
}
void bg3_visible_end(VkCommandBuffer cb, int query) {
    if (query >= 0) g_end(cb, g_pool, (uint32_t)query);
}
void bg3_visible_frame(void) {
    if (!g_pool) return;
    const uint32_t at = ++g_frame % EVERY;
    if (at == 0) {
        g_reset(g_dev, g_pool, 0, MOST);
        __atomic_store_n(&g_taken, 0, __ATOMIC_RELAXED), __atomic_store_n(&g_counts, 1, __ATOMIC_RELEASE);
    } else if (at == 1) __atomic_store_n(&g_counts, 0, __ATOMIC_RELEASE);
    else if (at == LATER) {
        static struct { uint64_t pixels, there; } got[MOST];
        uint32_t n = __atomic_load_n(&g_taken, __ATOMIC_ACQUIRE), missing = 0;
        if (n > MOST) n = MOST;
        if (!n) return;
        memset(got, 0, n * sizeof *got);
        g_results(g_dev, g_pool, 0, n, n * sizeof *got, got, sizeof *got, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        Visible v = {0};
        uint64_t most[5] = {0}; // triangles of the largest that can't be seen
        for (uint32_t i = 0; i < n; i++) {
            if (!got[i].there) { missing++; continue; }
            bg3_visible_add(&v, g_triangles[i], got[i].pixels);
            uint64_t t = got[i].pixels ? 0 : g_triangles[i];
            for (int k = 0; k < 5; k++) if (t > most[k]) { const uint64_t was = most[k]; most[k] = t, t = was; }
        }
        fprintf(stderr, "[visible] %u draws, %llu triangles; without a pixel %u draws, %llu triangles; the largest of those %llu %llu %llu %llu %llu; %u not there\n", v.draws,
                (unsigned long long)v.triangles, v.unseen, (unsigned long long)v.unseen_triangles, (unsigned long long)most[0], (unsigned long long)most[1],
                (unsigned long long)most[2], (unsigned long long)most[3], (unsigned long long)most[4], missing);
    }
}
void bg3_visible_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev) {
    if (!bg3_visible_wanted() || g_pool) return;
    g_begin = (PFN_vkCmdBeginQuery)gdpa(dev, "vkCmdBeginQuery"), g_end = (PFN_vkCmdEndQuery)gdpa(dev, "vkCmdEndQuery");
    g_results = (PFN_vkGetQueryPoolResults)gdpa(dev, "vkGetQueryPoolResults");
    if (!(g_reset = (PFN_vkResetQueryPool)gdpa(dev, "vkResetQueryPool"))) g_reset = (PFN_vkResetQueryPool)gdpa(dev, "vkResetQueryPoolEXT");
    PFN_vkCreateQueryPool create = (PFN_vkCreateQueryPool)gdpa(dev, "vkCreateQueryPool");
    const VkQueryPoolCreateInfo q = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_OCCLUSION, .queryCount = MOST};
    VkQueryPool pool = VK_NULL_HANDLE;
    const VkResult r = g_begin && g_end && g_results && g_reset && create ? create(dev, &q, NULL, &pool) : VK_ERROR_FEATURE_NOT_PRESENT;
    if (r) { fprintf(stderr, "[visible] can't be counted: %d\n", (int)r); return; }
    g_dev = dev;
    g_reset(dev, pool, 0, MOST);
    g_pool = pool;
    fprintf(stderr, "[visible] things without a pixel are counted, one frame in %d\n", EVERY);
}
