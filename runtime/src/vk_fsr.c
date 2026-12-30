// FSR 2 makes the picture of 1280x720 out of the smaller one that was drawn and the picture before. Its largest step takes 2.2 ms per frame on the
// console with handheld clocks. For each of the 921,600 points it reads 16 of the picture before and works out their weights with 16 sines.
//
//   BG3_QUICK_FSR=1   five filtered reads instead, each of which takes in up to four points, and weights without sines: (q/4-1)^2 (q-1) (-1 + 0.5225q - 0.0851q^2)
//                     with q the square of the distance, right to 0.005 and exact at whole points, so nothing changes while the picture stands.
//                     The four corners of the 16 are left out; they weigh next to nothing. The five reads are as in Arm's ASR.
//                     BG3_AB=fsr:<seconds> takes turns with the game's own.
//
// The game's shader is recognized as a whole, by all of its words, and only then changed: a block of instructions is taken out and ours put in its
// place (vk_fsr_patch.h). The game's own stays, too, as it takes over in turns.
#include "vk_fsr.h"
#include "upscale.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vk_fsr_patch.h"

enum { WORDS = 8, NEW = FSR_WORDS + sizeof FSR_CONSTANTS / 4 + sizeof FSR_READS / 4 - (FSR_TO - FSR_FROM) };
static struct { VkShaderModule game, ours; } g_shader[WORDS];
static struct { uint64_t game, ours; } g_pipeline[WORDS];
static uint32_t g_shaders, g_pipelines;

int bg3_fsr_wanted(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("BG3_QUICK_FSR"); on = e && atoi(e) > 0 && !bg3_upscale_wanted(); }
    return on;
}
static int is_it(const uint32_t *w, size_t n) {
    uint64_t h = 14695981039346656037ull;
    if (n != FSR_WORDS) return 0;
    for (size_t i = 0; i < n; i++) h = (h ^ w[i]) * 1099511628211ull;
    return h == FSR_IS;
}
static void change(const uint32_t *w, uint32_t *to) { // FSR_WORDS words into NEW
    const uint32_t *const start = to;
    memcpy(to, w, FSR_CONSTANTS_AT * 4), to[3] = FSR_BOUND, to += FSR_CONSTANTS_AT;
    memcpy(to, FSR_CONSTANTS, sizeof FSR_CONSTANTS), to += sizeof FSR_CONSTANTS / 4;
    memcpy(to, w + FSR_CONSTANTS_AT, (FSR_FROM - FSR_CONSTANTS_AT) * 4), to += FSR_FROM - FSR_CONSTANTS_AT;
    memcpy(to, FSR_READS, sizeof FSR_READS), to += sizeof FSR_READS / 4;
    memcpy(to, w + FSR_TO, (FSR_WORDS - FSR_TO) * 4), to += FSR_WORDS - FSR_TO;
    if (to - start != NEW) abort();
}
void bg3_fsr_shader(PFN_vkCreateShaderModule create, VkDevice dev, const VkShaderModuleCreateInfo *in, VkShaderModule made) {
    for (uint32_t i = 0; i < __atomic_load_n(&g_shaders, __ATOMIC_ACQUIRE); i++) // the handle came again for another shader
        if (g_shader[i].game == made) __atomic_store_n(&g_shader[i].game, VK_NULL_HANDLE, __ATOMIC_RELAXED);
    if (!bg3_fsr_wanted() || !is_it(in->pCode, in->codeSize / 4)) return;
    uint32_t *words = malloc(NEW * 4);
    if (!words) return;
    change(in->pCode, words);
    VkShaderModuleCreateInfo with = *in;
    with.pCode = words, with.codeSize = NEW * 4;
    VkShaderModule ours = VK_NULL_HANDLE;
    const VkResult r = create(dev, &with, NULL, &ours);
    free(words);
    const uint32_t i = r ? WORDS : __atomic_load_n(&g_shaders, __ATOMIC_RELAXED); // the game makes this one once per setting of FSR 2, on one thread
    fprintf(stderr, "[fsr] the largest step of FSR 2 with 5 reads instead of 16: %d\n", (int)r);
    if (i < WORDS) g_shader[i].game = made, g_shader[i].ours = ours, __atomic_store_n(&g_shaders, i + 1, __ATOMIC_RELEASE);
}
void bg3_fsr_pipeline(PFN_vkCreateComputePipelines create, VkDevice dev, VkPipelineCache cache, const VkComputePipelineCreateInfo *in, VkPipeline made) {
    for (uint32_t i = 0; i < __atomic_load_n(&g_pipelines, __ATOMIC_ACQUIRE); i++)
        if (g_pipeline[i].game == (uint64_t)made) __atomic_store_n(&g_pipeline[i].game, 0, __ATOMIC_RELAXED);
    for (uint32_t k = 0; k < __atomic_load_n(&g_shaders, __ATOMIC_ACQUIRE); k++) {
        if (g_shader[k].game != in->stage.module || !in->stage.module) continue;
        VkComputePipelineCreateInfo with = *in;
        with.stage.module = g_shader[k].ours;
        VkPipeline ours = VK_NULL_HANDLE;
        const VkResult r = create(dev, cache, 1, &with, NULL, &ours);
        const uint32_t i = r ? WORDS : __atomic_load_n(&g_pipelines, __ATOMIC_RELAXED);
        fprintf(stderr, "[fsr] its pipeline: %d\n", (int)r);
        if (i < WORDS) g_pipeline[i].ours = (uint64_t)ours, g_pipeline[i].game = (uint64_t)made, __atomic_store_n(&g_pipelines, i + 1, __ATOMIC_RELEASE);
        return;
    }
}
VkPipeline bg3_fsr_instead(VkPipeline p) {
    for (uint32_t i = 0; i < __atomic_load_n(&g_pipelines, __ATOMIC_ACQUIRE); i++)
        if (__atomic_load_n(&g_pipeline[i].game, __ATOMIC_RELAXED) == (uint64_t)p && !bg3_ab_off("fsr")) return (VkPipeline)g_pipeline[i].ours;
    return p;
}
