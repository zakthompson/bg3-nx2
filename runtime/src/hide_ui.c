// BG3_HIDE_UI=1, for pictures and films: a press of the right stick hides the interface and the next shows it again. The game keeps drawing it,
// but what is drawn with corners in two dimensions (R32G32_SFLOAT at location 0) and laid over the rest (blended) is left out. The picture of the
// world is a flat rectangle as well, but it isn't blended. Two more presses hide a little less, for a driver where the first way hides too much.
#include "hide_ui.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { SLOTS = 1 << 12, GONE = 1 };
static uint64_t g_flat[SLOTS]; // open addressing by the pipeline's handle; GONE: no longer the interface's
static uint32_t g_count, g_reused;
static int g_hidden;

int bg3_hide_ui_wanted(void) {
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("BG3_HIDE_UI");
        v = e && atoi(e) == 1;
    }
    return v;
}
int bg3_hide_ui_now(void) { return __atomic_load_n(&g_hidden, __ATOMIC_RELAXED); }
int bg3_hide_ui_pressed(void) {
    if (!bg3_hide_ui_wanted()) return 0;
    const int now = (bg3_hide_ui_now() + 1) % 4;
    __atomic_store_n(&g_hidden, now, __ATOMIC_RELAXED);
    fprintf(stderr, "[ui] %s; %u kinds of drawing are the interface's, %u handles were given to others since\n", now == 1 ? "hidden" : now == 2 ? "hidden, but for the first drawing of a pass" : now ? "hidden, but for what has no index" : "shown", __atomic_load_n(&g_count, __ATOMIC_RELAXED), __atomic_load_n(&g_reused, __ATOMIC_RELAXED));
    return 1;
}
static uint32_t slot(uint64_t h) { return (uint32_t)((h >> 4) * 0x9e3779b97f4a7c15ull >> 52); }
void bg3_hide_ui_pipeline(VkPipeline p, const VkGraphicsPipelineCreateInfo *of) {
    if (!bg3_hide_ui_wanted() || !p || !of->pVertexInputState) return;
    const VkPipelineVertexInputStateCreateInfo *v = of->pVertexInputState;
    int flat = 0;
    for (uint32_t i = 0; i < v->vertexAttributeDescriptionCount; i++)
        flat |= !v->pVertexAttributeDescriptions[i].location && v->pVertexAttributeDescriptions[i].format == VK_FORMAT_R32G32_SFLOAT;
    const VkPipelineColorBlendStateCreateInfo *b = of->pColorBlendState;
    const VkPipelineColorBlendAttachmentState *a = b && b->attachmentCount ? b->pAttachments : NULL;
    static uint32_t logged;
    if (flat && getenv("BG3_HIDE_UI_LOG") && __atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 3000)
        fprintf(stderr, "[ui] flat: %u attributes, stride %u, targets %u, blended %d (%d %d), stencil %d\n", v->vertexAttributeDescriptionCount, v->vertexBindingDescriptionCount ? v->pVertexBindingDescriptions[0].stride : 0,
                b ? b->attachmentCount : 0, a ? (int)a->blendEnable : -1, a ? (int)a->srcColorBlendFactor : -1, a ? (int)a->dstColorBlendFactor : -1, of->pDepthStencilState ? (int)of->pDepthStencilState->stencilTestEnable : -1);
    const uint64_t h = (uint64_t)p;
    if (!flat || !a || !a->blendEnable) { // a driver may give this one the handle of an interface pipeline that is gone
        for (uint32_t k = slot(h), n = 0; n < SLOTS; k = (k + 1) % SLOTS, n++) {
            uint64_t is = __atomic_load_n(&g_flat[k], __ATOMIC_ACQUIRE);
            if (is == h && __atomic_compare_exchange_n(&g_flat[k], &is, h | GONE, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) __atomic_fetch_add(&g_reused, 1, __ATOMIC_RELAXED);
            if (is == h || !is) return;
        }
        return;
    }
    for (uint32_t k = slot(h), n = 0; n < SLOTS; k = (k + 1) % SLOTS, n++) {
        uint64_t is = 0;
        if (__atomic_compare_exchange_n(&g_flat[k], &is, h, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            __atomic_fetch_add(&g_count, 1, __ATOMIC_RELAXED);
            return;
        }
        if (is == h) return;
        if (is == (h | GONE) && __atomic_compare_exchange_n(&g_flat[k], &is, h, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
    }
}
int bg3_hide_ui_draws(VkPipeline p) {
    const uint64_t h = (uint64_t)p;
    for (uint32_t k = slot(h), n = 0; n < SLOTS; k = (k + 1) % SLOTS, n++) {
        const uint64_t is = __atomic_load_n(&g_flat[k], __ATOMIC_ACQUIRE);
        if (is == h) return 1;
        if (!is) return 0;
    }
    return 0;
}
