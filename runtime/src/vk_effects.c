// What can be seen through is drawn in a pass of its own, layer upon layer: in a cloud of smoke 10 million pixels, 26 times the whole picture, and 6 of
// the 36 ms that the console's graphics chip needs for such a frame (log 431). Its time goes by the pixels.
//
//   BG3_EFFECTS_LOG=1  every seven seconds, so that it seldom meets the profiler's, one frame in which each draw of this pass is timed and its pixels are counted (needs BG3_VK_PROFILE=2)
//   BG3_EFFECTS_LOG=2  only which pipelines there are and how often each draws, for a computer that can't count pixels
#include "vk_effects.h"
#include "../../platform/os/os.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PIPES = 1 << 14, DRAWS = 512, LATER = 5 };
static EffectPipe g_pipe[PIPES]; // open addressing; what is in it stays
static uint32_t g_pipes;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static VkDevice g_dev;
static VkQueryPool g_times, g_counts;
static double g_ms_per_tick;
static int g_now;           // this frame is measured
static uint32_t g_draws, g_frame;
static struct { const EffectPipe *pipe; uint32_t vertices, instances, width; } g_draw[DRAWS];
static PFN_vkCmdWriteTimestamp g_stamp;
static PFN_vkCmdBeginQuery g_begin;
static PFN_vkCmdEndQuery g_end;
static PFN_vkResetQueryPool g_reset;
static PFN_vkGetQueryPoolResults g_results;

static int logs(void) {
    static int v = -1;
    if (v < 0) { const char *e = getenv("BG3_EFFECTS_LOG"); v = e ? atoi(e) : 0; }
    return v;
}
static uint32_t hash_of(uint64_t h) { return (uint32_t)((h ^ h >> 33) * 0xff51afd7ed558ccdull >> 40); }

void bg3_effects_pipeline(VkPipeline p, const VkGraphicsPipelineCreateInfo *in) {
    const uint64_t h = (uint64_t)p;
    if (!h) return;
    EffectPipe is = {0};
    if (in->pColorBlendState && in->pColorBlendState->attachmentCount) {
        const VkPipelineColorBlendAttachmentState *b = in->pColorBlendState->pAttachments;
        is.blends = b->blendEnable != 0, is.from = (uint8_t)b->srcColorBlendFactor, is.to = (uint8_t)b->dstColorBlendFactor;
        is.alpha_from = (uint8_t)b->srcAlphaBlendFactor, is.alpha_to = (uint8_t)b->dstAlphaBlendFactor;
    }
    if (in->pDepthStencilState) is.writes_depth = in->pDepthStencilState->depthWriteEnable != 0, is.tests_depth = in->pDepthStencilState->depthTestEnable != 0;
    for (uint32_t i = 0; in->pVertexInputState && i < in->pVertexInputState->vertexBindingDescriptionCount; i++) {
        const VkVertexInputBindingDescription *b = &in->pVertexInputState->pVertexBindingDescriptions[i];
        *(b->inputRate == VK_VERTEX_INPUT_RATE_INSTANCE ? &is.instanced : &is.vertex) += (uint8_t)b->stride;
    }
    pthread_mutex_lock(&g_lock);
    for (uint32_t i = 0, k = hash_of(h); i < 64; i++) {
        EffectPipe *e = &g_pipe[(k + i) % PIPES];
        const uint64_t old = __atomic_load_n(&e->pipe, __ATOMIC_ACQUIRE);
        if (old && old != h) continue;
        is.n = old ? e->n : ++g_pipes; // a handle that comes again: nobody draws with the old one any more
        memcpy(&e->n, &is.n, sizeof is - offsetof(EffectPipe, n));
        __atomic_store_n(&e->pipe, h, __ATOMIC_RELEASE);
        break;
    }
    pthread_mutex_unlock(&g_lock);
}
const EffectPipe *bg3_effects_about(VkPipeline p) {
    const uint64_t h = (uint64_t)p;
    for (uint32_t i = 0, k = hash_of(h); i < 64; i++) {
        const uint64_t e = __atomic_load_n(&g_pipe[(k + i) % PIPES].pipe, __ATOMIC_ACQUIRE);
        if (e == h) return &g_pipe[(k + i) % PIPES];
        if (!e) return NULL;
    }
    return NULL;
}
// Particles have 64 or 96 bytes for each instance, sheets of light and smoke small models of their own. Hair is drawn like the figures it belongs
// to, and glass like other things: 28 bytes for a vertex. Those stay sharp.
int bg3_effects_soft(const EffectPipe *p) { return p && p->blends && !p->writes_depth && p->vertex != 28; }

int bg3_effects_begin(VkCommandBuffer cb, const EffectState *s, uint32_t vertices, uint32_t instances) {
    if (__builtin_expect(!__atomic_load_n(&g_now, __ATOMIC_RELAXED), 1)) return -1;
    const uint32_t i = __atomic_fetch_add(&g_draws, 1, __ATOMIC_RELAXED);
    if (i >= DRAWS) return -1;
    g_draw[i].pipe = s->pipe, g_draw[i].vertices = vertices, g_draw[i].instances = instances, g_draw[i].width = s->width;
    if (!g_times) return -1;
    g_stamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_times, 2 * i);
    g_begin(cb, g_counts, i, 0);
    return (int)i;
}
void bg3_effects_end(VkCommandBuffer cb, int draw) {
    if (draw < 0) return;
    g_end(cb, g_counts, (uint32_t)draw);
    g_stamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_times, 2 * (uint32_t)draw + 1);
}
static void tell(void) {
    static struct { const EffectPipe *pipe; uint32_t draws, triangles; double ms, pixels; } by[DRAWS];
    const uint32_t n = g_draws < DRAWS ? g_draws : DRAWS;
    uint32_t kinds = 0;
    double ms = 0, pixels = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint64_t t[2] = {0}, count = 0;
        double took = 0;
        if (g_times && !g_results(g_dev, g_times, 2 * i, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT) && t[1] > t[0]) took = (double)(t[1] - t[0]) * g_ms_per_tick;
        if (g_times) g_results(g_dev, g_counts, i, 1, sizeof count, &count, 8, VK_QUERY_RESULT_64_BIT);
        uint32_t k = 0;
        while (k < kinds && by[k].pipe != g_draw[i].pipe) k++;
        if (k == kinds) memset(&by[kinds++], 0, sizeof *by), by[k].pipe = g_draw[i].pipe;
        by[k].draws++, by[k].triangles += g_draw[i].vertices / 3 * g_draw[i].instances, by[k].ms += took, by[k].pixels += (double)count;
        ms += took, pixels += (double)count;
    }
    if (n) fprintf(stderr, "[effects] %u draws, %.2f ms, %.2f million pixels, by pipeline:\n", g_draws, ms, pixels / 1e6);
    for (uint32_t shown = 0; shown < 12 && shown < kinds; shown++) {
        uint32_t most = 0;
        for (uint32_t k = 1; k < kinds; k++) if (by[k].ms > by[most].ms || (by[k].ms == by[most].ms && by[k].draws > by[most].draws)) most = k;
        if (!by[most].draws) break;
        const EffectPipe none = {0}, *p = by[most].pipe ? by[most].pipe : &none;
        fprintf(stderr, "[effects]   %5.2f ms %6.2f M pixels %4u draws %7u triangles: pipeline %u, blends %d (%u %u, %u %u), depth tested %d written %d, vertex %u instance %u\n", by[most].ms,
                by[most].pixels / 1e6, by[most].draws, by[most].triangles, p->n, p->blends, p->from, p->to, p->alpha_from, p->alpha_to, p->tests_depth, p->writes_depth, p->vertex, p->instanced);
        by[most].ms = -1, by[most].draws = 0;
    }
}
void bg3_effects_frame(void) {
    static uint64_t last;
    if (!logs() || (logs() == 1 && !g_times)) return;
    g_frame++;
    if (g_now) { __atomic_store_n(&g_now, 0, __ATOMIC_RELAXED), g_frame = 0; return; }
    if (g_draws && g_frame == LATER) tell(), g_draws = 0;
    const uint64_t now = os_monotonic_ns();
    if (g_frame < LATER || now - last < 7000000000ull) return;
    last = now, g_draws = 0;
    if (g_times) g_reset(g_dev, g_times, 0, 2 * DRAWS), g_reset(g_dev, g_counts, 0, DRAWS);
    __atomic_store_n(&g_now, 1, __ATOMIC_RELEASE);
}
void bg3_effects_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev, float ns_per_tick) { // only if the device counts pixels
    if (logs() != 1 || g_dev) return;
    g_stamp = (PFN_vkCmdWriteTimestamp)gdpa(dev, "vkCmdWriteTimestamp");
    g_begin = (PFN_vkCmdBeginQuery)gdpa(dev, "vkCmdBeginQuery"), g_end = (PFN_vkCmdEndQuery)gdpa(dev, "vkCmdEndQuery");
    g_results = (PFN_vkGetQueryPoolResults)gdpa(dev, "vkGetQueryPoolResults");
    if (!(g_reset = (PFN_vkResetQueryPool)gdpa(dev, "vkResetQueryPool"))) g_reset = (PFN_vkResetQueryPool)gdpa(dev, "vkResetQueryPoolEXT");
    PFN_vkCreateQueryPool create = (PFN_vkCreateQueryPool)gdpa(dev, "vkCreateQueryPool");
    const VkQueryPoolCreateInfo t = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 2 * DRAWS};
    const VkQueryPoolCreateInfo c = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_PIPELINE_STATISTICS, .queryCount = DRAWS,
                                     .pipelineStatistics = VK_QUERY_PIPELINE_STATISTIC_FRAGMENT_SHADER_INVOCATIONS_BIT};
    VkQueryPool times = VK_NULL_HANDLE;
    if (!g_stamp || !g_begin || !g_end || !g_results || !g_reset || !create || create(dev, &t, NULL, &times) || create(dev, &c, NULL, &g_counts)) {
        fprintf(stderr, "[effects] can't be measured here\n");
        return;
    }
    g_dev = dev, g_ms_per_tick = ns_per_tick / 1e6, g_times = times;
}
