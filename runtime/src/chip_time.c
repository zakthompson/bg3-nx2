// The time that the graphics chip works on a frame, without the time it waits for the processor: each command buffer writes the time at
// its start and at its end, and what these spans cover together is counted. Costs two short commands per command buffer.
//
// A frame's times are read three frames later, when the chip has long been done with it; what isn't there then is left out.
#include "chip_time.h"
#include "../../platform/os/os.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

enum { FRAMES = 4, SPANS = 256, TICKS = SPANS * 2, KNOWN = 1024 };
static VkDevice g_dev;
static VkQueryPool g_pool;
static float g_ns;
static uint64_t g_mask;
static uint32_t g_frame, g_taken[FRAMES], g_us, g_n;
static struct { VkCommandBuffer cb; uint32_t at; } g_open[KNOWN]; // which place a command buffer has whose end is still to come; at: the place + 1
static PFN_vkBeginCommandBuffer g_begin;
static PFN_vkEndCommandBuffer g_end;
static PFN_vkCmdWriteTimestamp g_stamp;
static PFN_vkResetQueryPool g_reset;
static PFN_vkGetQueryPoolResults g_results;

int bg3_chip_wanted(void) {
    static int on = -1;
    if (on < 0) {
        const char *a = getenv("BG3_RENDER_SIZE"), *b = getenv("BG3_CHIP_LOG"), *c = getenv("BG3_UNSEEN");
        on = (a && *a) || (c && atoi(c) > 0) || (b && atoi(b) > 0);
    }
    return on;
}
static int by_start(const void *a, const void *b) {
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}
uint64_t bg3_chip_covered(uint64_t (*span)[2], uint32_t n) {
    uint64_t sum = 0, end = 0;
    qsort(span, n, sizeof *span, by_start);
    for (uint32_t i = 0; i < n; i++) {
        const uint64_t from = i && span[i][0] < end ? end : span[i][0];
        if (span[i][1] > from) sum += span[i][1] - from, end = span[i][1];
    }
    return sum;
}
// Too little time: from 90% of a frame on, until it is below 75. What is left out because of it (far shadows, fine smoke) makes up to 3.2 ms, a tenth
// of a frame, and mustn't bring itself back.
static int g_busy;
static int busy(int before, double chip_ms, double frame_ms) { // with each picture
    static double chip, frame;
    if (chip_ms <= 0 || frame_ms > 200) return before; // not known; or loading
    chip += (chip_ms - chip) / 16, frame += (frame_ms - frame) / 16;
    return chip > (before ? .75 : .9) * frame;
}
int bg3_chip_busy(void) { return __atomic_load_n(&g_busy, __ATOMIC_RELAXED); }
static uint32_t slot(VkCommandBuffer cb, uint32_t k) { return ((uint32_t)((uint64_t)(uintptr_t)cb >> 4) * 2654435761u + k) % KNOWN; }

static VkResult begin(VkCommandBuffer cb, const VkCommandBufferBeginInfo *info) {
    const VkResult r = g_begin(cb, info);
    if (r || !g_pool) return r;
    const uint32_t f = __atomic_load_n(&g_frame, __ATOMIC_ACQUIRE) % FRAMES, i = __atomic_fetch_add(&g_taken[f], 1, __ATOMIC_RELAXED);
    if (i >= SPANS) return r;
    for (uint32_t k = 0; k < 8; k++) { // only the thread that records a command buffer uses its entry
        const uint32_t s = slot(cb, k);
        VkCommandBuffer none = NULL;
        if (__atomic_load_n(&g_open[s].cb, __ATOMIC_RELAXED) != cb && !__atomic_compare_exchange_n(&g_open[s].cb, &none, cb, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) continue;
        g_open[s].at = f * TICKS + i * 2 + 1;
        g_stamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_pool, f * TICKS + i * 2);
        break;
    }
    return r;
}
static VkResult end(VkCommandBuffer cb) {
    for (uint32_t k = 0; g_pool && k < 8; k++) {
        const uint32_t s = slot(cb, k);
        if (__atomic_load_n(&g_open[s].cb, __ATOMIC_ACQUIRE) != cb) continue;
        g_stamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_pool, g_open[s].at);
        __atomic_store_n(&g_open[s].cb, NULL, __ATOMIC_RELEASE);
        break;
    }
    return g_end(cb);
}
void bg3_chip_frame(void) {
    if (!g_pool) return;
    static struct { uint64_t t, there; } got[TICKS];
    static uint64_t span[SPANS][2];
    const uint32_t f = (g_frame + 1) % FRAMES; // the oldest, and the next to be filled
    uint32_t n = __atomic_load_n(&g_taken[f], __ATOMIC_ACQUIRE), used = 0;
    if (n > SPANS) n = SPANS;
    if (n) {
        memset(got, 0, n * 2 * sizeof *got);
        g_results(g_dev, g_pool, f * TICKS, n * 2, n * 2 * sizeof *got, got, sizeof *got, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        for (uint32_t i = 0; i < n; i++) {
            const uint64_t a = got[i * 2].t & g_mask, b = got[i * 2 + 1].t & g_mask;
            if (got[i * 2].there && got[i * 2 + 1].there && b > a && (double)(b - a) * g_ns < 1e9) span[used][0] = a, span[used++][1] = b;
        }
        if (used) {
            const uint32_t us = (uint32_t)((double)bg3_chip_covered(span, used) * g_ns / 1000);
            __atomic_store_n(&g_us, us, __ATOMIC_RELAXED), __atomic_fetch_add(&g_n, 1, __ATOMIC_RELEASE);
        }
    }
    g_reset(g_dev, g_pool, f * TICKS, TICKS);
    __atomic_store_n(&g_taken[f], 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_frame, g_frame + 1, __ATOMIC_RELEASE);
    static uint64_t last;
    const uint64_t now = os_monotonic_ns();
    if (last) __atomic_store_n(&g_busy, busy(g_busy, g_us / 1e3, (double)(now - last) / 1e6), __ATOMIC_RELAXED);
    last = now;
    static const char *log;
    static uint32_t frames;
    static uint64_t sum;
    if (!log && !(log = getenv("BG3_CHIP_LOG"))) log = "";
    sum += g_us;
    if (++frames % 300 == 0) {
        if (atoi(log) > 0) fprintf(stderr, "[chip] %.2f ms per frame over 300 frames; %u of %u command buffers in the last\n", (double)sum / 300e3, used, n);
        sum = 0;
    }
}
uint32_t bg3_chip_us(uint32_t *n) {
    if (n) *n = __atomic_load_n(&g_n, __ATOMIC_ACQUIRE);
    return __atomic_load_n(&g_us, __ATOMIC_RELAXED);
}
void bg3_chip_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev, float ns_per_tick, uint32_t valid_bits) {
    if (!bg3_chip_wanted() || g_pool || !valid_bits || ns_per_tick <= 0) return;
    g_stamp = (PFN_vkCmdWriteTimestamp)gdpa(dev, "vkCmdWriteTimestamp");
    g_results = (PFN_vkGetQueryPoolResults)gdpa(dev, "vkGetQueryPoolResults");
    if (!(g_reset = (PFN_vkResetQueryPool)gdpa(dev, "vkResetQueryPool"))) g_reset = (PFN_vkResetQueryPool)gdpa(dev, "vkResetQueryPoolEXT");
    PFN_vkCreateQueryPool create = (PFN_vkCreateQueryPool)gdpa(dev, "vkCreateQueryPool");
    const VkQueryPoolCreateInfo q = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = FRAMES * TICKS};
    VkQueryPool pool = VK_NULL_HANDLE;
    const VkResult r = g_stamp && g_results && g_reset && create ? create(dev, &q, NULL, &pool) : VK_ERROR_FEATURE_NOT_PRESENT;
    if (r) { fprintf(stderr, "[chip] its time can't be measured: %d\n", (int)r); return; }
    g_dev = dev, g_ns = ns_per_tick, g_mask = valid_bits >= 64 ? ~0ull : (1ull << valid_bits) - 1;
    g_reset(dev, pool, 0, FRAMES * TICKS);
    g_pool = pool;
    fprintf(stderr, "[chip] its time per frame is measured; %.3f ns per tick, %u bits\n", (double)ns_per_tick, valid_bits);
}
PFN_vkVoidFunction bg3_chip_function(const char *name, PFN_vkVoidFunction driver) {
    if (!bg3_chip_wanted() || !driver) return driver;
    if (!strcmp(name, "vkBeginCommandBuffer")) return g_begin = (PFN_vkBeginCommandBuffer)driver, (PFN_vkVoidFunction)begin;
    if (!strcmp(name, "vkEndCommandBuffer")) return g_end = (PFN_vkEndCommandBuffer)driver, (PFN_vkVoidFunction)end;
    return driver;
}
