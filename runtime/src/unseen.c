// Leaves out what can't be seen. On the Nautiloid two thirds of the triangles in the picture belong to things without a single pixel in it, and in
// Act 3 half of them (visible.c); the game's own test against what is in front misses them. Here the graphics chip tells: around each draw of the
// G-buffer pass, which comes after a pass that has drawn the depth of the same things, there is an occlusion query. A thing without a pixel
// is left out of all three passes from then on, but drawn again every AGAIN frames to ask once more.
//
// So a thing that comes into view is missing for up to AGAIN frames and those that a result takes. This is for measuring what can be gained
// (BG3_UNSEEN=<triangles>, in turns with BG3_AB=unseen:<s>); for playing, what is left out has to be asked about in every frame.
//
// Smaller things than that are drawn without a look: asking about all of the 700 in a frame of Act 3 cost more than it saved (log 172).
//
// A thing is known by its model and how it is turned (bg3_vk_index_which), and by its place. Places count from the camera, so they move with it:
// one is taken for the same if it is within a metre, and it is only left out if all of its kind so near can't be seen.
#include "unseen.h"
#include "vk_ab.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { THINGS = 1 << 13, FRAMES = 5, ASKED = 2048, AGAIN = 16, SURE = 2 };
typedef struct { uint64_t which; float place[3]; uint32_t met, decided; uint8_t unseen, skip, passes; } Thing; // met, decided: frames; unseen: how often in a row, 255 at the most
static Thing g_thing[THINGS]; // open addressing; 0 stands for "not known" outside, so numbers are one higher there
static uint32_t g_things, g_frame = 1, g_life;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static VkDevice g_dev;
static VkQueryPool g_pool;
static struct { uint32_t thing, life; } g_asked[FRAMES][ASKED];
static uint32_t g_asks[FRAMES];
static PFN_vkCmdBeginQuery g_begin;
static PFN_vkCmdEndQuery g_end;
static PFN_vkResetQueryPool g_reset;
static PFN_vkGetQueryPoolResults g_results;
static int g_off;
static uint64_t g_left_out[4], g_drawn[4]; // triangles, by pass

static uint64_t g_took[UNSEEN_TIMES], g_times[UNSEEN_TIMES];
void bg3_unseen_took(int what, uint64_t since) {
    __atomic_fetch_add(g_took + what, bg3_unseen_ticks() - since, __ATOMIC_RELAXED);
    __atomic_fetch_add(g_times + what, 1, __ATOMIC_RELAXED);
}
static void tell_times(uint32_t frames) {
    static const char *const name[UNSEEN_TIMES] = {"reading which", "deciding", "asking", "answers", "reset"};
    uint64_t hz;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(hz));
    fprintf(stderr, "[unseen] work per frame:");
    for (int i = 0; i < UNSEEN_TIMES; i++) {
        const double took = (double)__atomic_exchange_n(g_took + i, 0, __ATOMIC_RELAXED), times = (double)__atomic_exchange_n(g_times + i, 0, __ATOMIC_RELAXED);
        fprintf(stderr, "%s %s %.3f ms, %.0f times", i ? ";" : "", name[i], took * 1e3 / (double)hz / frames, times / frames);
    }
    fprintf(stderr, "\n");
}
int bg3_unseen_wanted(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("BG3_UNSEEN"); on = e && atoi(e) > 0 ? atoi(e) : 0; }
    return on;
}
int bg3_unseen_on(void) { return g_pool && !__atomic_load_n(&g_off, __ATOMIC_RELAXED); }
static void forget(void) { memset(g_thing, 0, sizeof g_thing), g_things = 0, g_life++; }
static float apart(const float *a, const float *b) {
    float sum = 0;
    for (int k = 0; k < 3; k++) sum += (a[k] - b[k]) * (a[k] - b[k]);
    return sum;
}
int bg3_unseen_skip(int pass, uint64_t which, const float *place, uint32_t triangles, uint32_t *thing) {
    *thing = 0;
    if (!which) return 0;
    int skip = 0;
    pthread_mutex_lock(&g_lock);
    if (g_things > THINGS * 3 / 4) forget();
    const uint32_t start = (uint32_t)(which >> 40) % THINGS;
    uint32_t i = start, best = THINGS;
    float nearest = 1;
    int all = 1;
    for (; g_thing[i].which; i = (i + 1) % THINGS) {
        Thing *t = g_thing + i;
        if (t->which != which) continue;
        const float d = apart(t->place, place);
        if (!(d < 1)) continue;
        if (g_frame - t->met <= AGAIN) all &= t->unseen >= SURE; // one that hasn't been drawn for long says nothing
        if (d < nearest && !(t->met == g_frame && t->passes >> pass & 1)) nearest = d, best = i; // the same pass has had this one: a twin
    }
    if (best == THINGS) {
        best = i, all = 0, g_things++;
        g_thing[i] = (Thing){.which = which};
    }
    Thing *t = g_thing + best;
    if (t->met != g_frame) t->met = g_frame, t->passes = 0;
    t->passes |= (uint8_t)(1 << pass);
    memcpy(t->place, place, sizeof t->place);
    if (t->decided != g_frame) t->decided = g_frame, t->skip = all && t->unseen >= SURE && (g_frame + best) % AGAIN; // all passes of a frame do the same
    skip = t->skip;
    *thing = best + 1;
    if (skip) g_left_out[pass] += triangles; else g_drawn[pass] += triangles;
    pthread_mutex_unlock(&g_lock);
    return skip;
}
static void answer(uint32_t thing, uint32_t life, uint64_t pixels) { // with the lock
    if (!thing || life != g_life) return;
    Thing *t = g_thing + thing - 1;
    t->unseen = pixels ? 0 : t->unseen < 255 ? t->unseen + 1 : 255;
}
int bg3_unseen_begin(VkCommandBuffer cb, uint32_t thing) {
    if (!thing || !g_pool) return -1;
    pthread_mutex_lock(&g_lock);
    const uint32_t f = g_frame % FRAMES, i = g_asks[f];
    if (i < ASKED) g_asks[f]++, g_asked[f][i].thing = thing, g_asked[f][i].life = g_life;
    pthread_mutex_unlock(&g_lock);
    if (i >= ASKED) return -1;
    g_begin(cb, g_pool, f * ASKED + i, 0);
    return (int)(f * ASKED + i);
}
void bg3_unseen_end(VkCommandBuffer cb, int query) {
    if (query >= 0) g_end(cb, g_pool, (uint32_t)query);
}
void bg3_unseen_frame(void) {
    if (!g_pool) return;
    static struct { uint64_t pixels, there; } got[ASKED];
    static uint32_t frames, on;
    pthread_mutex_lock(&g_lock);
    g_frame++;
    const uint32_t f = g_frame % FRAMES, n = g_asks[f]; // the oldest, and the next to be filled
    if (n) {
        const uint64_t t0 = bg3_unseen_ticks();
        memset(got, 0, n * sizeof *got);
        g_results(g_dev, g_pool, f * ASKED, n, n * sizeof *got, got, sizeof *got, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        for (uint32_t i = 0; i < n; i++) if (got[i].there) answer(g_asked[f][i].thing, g_asked[f][i].life, got[i].pixels);
        bg3_unseen_took(UNSEEN_T_ANSWERS, t0);
        const uint64_t t1 = bg3_unseen_ticks();
        g_reset(g_dev, g_pool, f * ASKED, n); // only those that were used
        bg3_unseen_took(UNSEEN_T_RESET, t1);
        g_asks[f] = 0;
    }
    const int off = bg3_ab_off("unseen");
    if (off != g_off) forget(), __atomic_store_n(&g_off, off, __ATOMIC_RELAXED);
    on += !off;
    if (++frames % 600 == 0) {
        tell_times(on ? on : 1), on = 0; // per frame with this switched on
        fprintf(stderr, "[unseen] left out, of all known triangles: depth %.0f%%, picture %.0f%%, motion %.0f%%; %u things\n", 100. * (double)g_left_out[1] / (double)(g_left_out[1] + g_drawn[1] + 1),
                100. * (double)g_left_out[2] / (double)(g_left_out[2] + g_drawn[2] + 1), 100. * (double)g_left_out[3] / (double)(g_left_out[3] + g_drawn[3] + 1), g_things);
        memset(g_left_out, 0, sizeof g_left_out), memset(g_drawn, 0, sizeof g_drawn);
    }
    pthread_mutex_unlock(&g_lock);
}
void bg3_unseen_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev) {
    if (!bg3_unseen_wanted() || g_pool) return;
    g_begin = (PFN_vkCmdBeginQuery)gdpa(dev, "vkCmdBeginQuery"), g_end = (PFN_vkCmdEndQuery)gdpa(dev, "vkCmdEndQuery");
    g_results = (PFN_vkGetQueryPoolResults)gdpa(dev, "vkGetQueryPoolResults");
    if (!(g_reset = (PFN_vkResetQueryPool)gdpa(dev, "vkResetQueryPool"))) g_reset = (PFN_vkResetQueryPool)gdpa(dev, "vkResetQueryPoolEXT");
    PFN_vkCreateQueryPool create = (PFN_vkCreateQueryPool)gdpa(dev, "vkCreateQueryPool");
    const VkQueryPoolCreateInfo q = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_OCCLUSION, .queryCount = FRAMES * ASKED};
    VkQueryPool pool = VK_NULL_HANDLE;
    const VkResult r = g_begin && g_end && g_results && g_reset && create ? create(dev, &q, NULL, &pool) : VK_ERROR_FEATURE_NOT_PRESENT;
    if (r) { fprintf(stderr, "[unseen] can't be asked for: %d\n", (int)r); return; }
    g_dev = dev;
    g_reset(dev, pool, 0, FRAMES * ASKED);
    g_pool = pool;
    fprintf(stderr, "[unseen] things without a pixel are left out, and tried again every %d frames\n", AGAIN);
}
