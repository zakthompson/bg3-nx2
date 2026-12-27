// Which of the things that the G-buffer pass draws can be seen at all. The depth pass before it has drawn the same things, so there a thing
// that is behind others, or outside the picture, leaves no pixel. Two frames in 30, one after the other, get an occlusion query around each draw;
// they are read some frames later. The second tells what would go wrong if things not seen in the first were left out. Only for measuring: BG3_VISIBLE_LOG=1.
// BG3_VISIBLE_LOG=2 looks at the sun's shadow maps instead. No depth pass comes before those, so what is drawn before the thing that hides it counts as seen.
#include "visible.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MOST = 4096, EVERY = 30, LATER = 5 };
static VkDevice g_dev;
static VkQueryPool g_pool;
static Drawn g_drawn[2][MOST];
static uint32_t g_taken[2], g_counts, g_frame; // g_counts: 1 or 2 for the first or second of the frames that are counted
static PFN_vkCmdBeginQuery g_begin;
static PFN_vkCmdEndQuery g_end;
static PFN_vkResetQueryPool g_reset;
static PFN_vkGetQueryPoolResults g_results;

int bg3_visible_wanted(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("BG3_VISIBLE_LOG"); on = e ? atoi(e) : 0; if (on < 0 || on > 2) on = 0; }
    return on;
}
static int by_which(const void *a, const void *b) {
    const Drawn *x = a, *y = b;
    return (x->which > y->which) - (x->which < y->which);
}
static uint32_t first_of(const Drawn *d, uint32_t n, uint64_t which) {
    uint32_t low = 0, high = n;
    while (low < high) {
        const uint32_t mid = (low + high) / 2;
        if (d[mid].which < which) low = mid + 1; else high = mid;
    }
    return low;
}
// The places count from the camera, so when it moves, all that stands still moves by the same. That is what most of the things agree on:
// each that is there once says by how much it moved, and the one with the most others within a centimetre is taken.
enum { VOICES = 256 };
#define NEAR .01f
static int same_place(const float *a, const float *b, const float *moved) {
    for (int k = 0; k < 3; k++) if (!(fabsf(b[k] - a[k] - moved[k]) < NEAR)) return 0;
    return 1;
}
static uint32_t agree(const Drawn *before, uint32_t n, const Drawn *now, uint32_t m, float *moved) {
    static const float none[3];
    float said[VOICES][3];
    uint32_t voices = 0, most = 0;
    for (uint32_t i = 0; i < m && voices < VOICES; i++) {
        const uint32_t at = now[i].which ? first_of(before, n, now[i].which) : n;
        if (at == n || before[at].which != now[i].which || (at + 1 < n && before[at + 1].which == now[i].which)) continue;
        for (int k = 0; k < 3; k++) said[voices][k] = now[i].place[k] - before[at].place[k];
        voices++;
    }
    for (uint32_t i = 0; i < voices; i++) {
        uint32_t others = 0;
        for (uint32_t k = 0; k < voices; k++) others += (uint32_t)same_place(said[k], said[i], none);
        if (others > most) most = others, memcpy(moved, said[i], 3 * sizeof *moved);
    }
    return most;
}
void bg3_visible_compare(Visible *v, Drawn *before, uint32_t n, const Drawn *now, uint32_t m) {
    qsort(before, n, sizeof *before, by_which);
    agree(before, n, now, m, v->moved);
    for (uint32_t i = 0; i < m; i++) {
        const Drawn *d = now + i;
        v->draws++, v->triangles += d->triangles;
        if (!d->pixels) v->unseen++, v->unseen_triangles += d->triangles;
        if (!d->which) continue;
        int known = 0, seen = 0;
        for (uint32_t at = first_of(before, n, d->which); at < n && before[at].which == d->which; at++)
            if (same_place(before[at].place, d->place, v->moved)) known = 1, seen |= before[at].pixels > 0;
        if (!known) continue;
        v->known++, v->known_triangles += d->triangles;
        if (seen) continue;
        if (d->pixels) v->back++, v->back_triangles += d->triangles;
        else v->left_out += d->triangles;
    }
}
int bg3_visible_on(void) { return g_pool && __atomic_load_n(&g_counts, __ATOMIC_ACQUIRE); }
int bg3_visible_begin(VkCommandBuffer cb, uint64_t triangles, uint64_t which, const float *place) {
    const uint32_t f = g_pool ? __atomic_load_n(&g_counts, __ATOMIC_ACQUIRE) : 0;
    if (!f) return -1;
    const uint32_t i = __atomic_fetch_add(&g_taken[f - 1], 1, __ATOMIC_RELAXED);
    if (i >= MOST) return -1;
    g_drawn[f - 1][i] = (Drawn){which, triangles, 0, {place[0], place[1], place[2]}};
    g_begin(cb, g_pool, (f - 1) * MOST + i, 0);
    return (int)((f - 1) * MOST + i);
}
void bg3_visible_end(VkCommandBuffer cb, int query) {
    if (query >= 0) g_end(cb, g_pool, (uint32_t)query);
}
static uint32_t read(int f) { // the pixels of what was drawn; what isn't there counts as seen
    static struct { uint64_t pixels, there; } got[MOST];
    uint32_t n = __atomic_load_n(&g_taken[f], __ATOMIC_ACQUIRE);
    if (n > MOST) n = MOST;
    if (!n) return 0;
    memset(got, 0, n * sizeof *got);
    g_results(g_dev, g_pool, (uint32_t)f * MOST, n, n * sizeof *got, got, sizeof *got, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    for (uint32_t i = 0; i < n; i++) g_drawn[f][i].pixels = got[i].there ? got[i].pixels : 1;
    return n;
}
void bg3_visible_frame(void) {
    if (!g_pool) return;
    const uint32_t at = ++g_frame % EVERY;
    if (at == 0) {
        g_reset(g_dev, g_pool, 0, 2 * MOST);
        g_taken[0] = g_taken[1] = 0;
        __atomic_store_n(&g_counts, 1, __ATOMIC_RELEASE);
    } else if (at <= 2) __atomic_store_n(&g_counts, at == 1 ? 2 : 0, __ATOMIC_RELEASE);
    else if (at == LATER) {
        const uint32_t n = read(0), m = read(1);
        if (!n || !m) return;
        Visible v = {0};
        bg3_visible_compare(&v, g_drawn[0], n, g_drawn[1], m);
        uint32_t untold = 0;
        uint64_t untold_triangles = 0;
        for (uint32_t i = 0; i < m; i++) if (!g_drawn[1][i].which) untold++, untold_triangles += g_drawn[1][i].triangles;
        fprintf(stderr, "[visible] %u draws, %llu triangles; without a pixel %u draws, %llu triangles; known from the frame before %u draws, %llu triangles; "
                "could be left out %llu triangles; seen again %u draws, %llu triangles; moved by %.3f %.3f %.3f; not told %u draws, %llu triangles\n", v.draws, (unsigned long long)v.triangles, v.unseen, (unsigned long long)v.unseen_triangles,
                v.known, (unsigned long long)v.known_triangles, (unsigned long long)v.left_out, v.back, (unsigned long long)v.back_triangles, v.moved[0], v.moved[1], v.moved[2], untold, (unsigned long long)untold_triangles);
    }
}
void bg3_visible_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev) {
    if (!bg3_visible_wanted() || g_pool) return;
    g_begin = (PFN_vkCmdBeginQuery)gdpa(dev, "vkCmdBeginQuery"), g_end = (PFN_vkCmdEndQuery)gdpa(dev, "vkCmdEndQuery");
    g_results = (PFN_vkGetQueryPoolResults)gdpa(dev, "vkGetQueryPoolResults");
    if (!(g_reset = (PFN_vkResetQueryPool)gdpa(dev, "vkResetQueryPool"))) g_reset = (PFN_vkResetQueryPool)gdpa(dev, "vkResetQueryPoolEXT");
    PFN_vkCreateQueryPool create = (PFN_vkCreateQueryPool)gdpa(dev, "vkCreateQueryPool");
    const VkQueryPoolCreateInfo q = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_OCCLUSION, .queryCount = 2 * MOST};
    VkQueryPool pool = VK_NULL_HANDLE;
    const VkResult r = g_begin && g_end && g_results && g_reset && create ? create(dev, &q, NULL, &pool) : VK_ERROR_FEATURE_NOT_PRESENT;
    if (r) { fprintf(stderr, "[visible] can't be counted: %d\n", (int)r); return; }
    g_dev = dev;
    g_reset(dev, pool, 0, 2 * MOST);
    g_pool = pool;
    fprintf(stderr, "[visible] things without a pixel are counted, two frames in %d\n", EVERY);
}
