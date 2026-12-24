// Lets the graphics chip keep the game's models in its cache.
//
// The driver (libouncevk) maps all memory that the CPU can write to, unless it's in the CPU's cache too, so that the graphics
// chip reads every byte from the main memory. The game keeps its vertices and indices in such memory, and drew only 40 to 80
// million triangles per second. Writes by the CPU don't need that: they go past its own cache, and before each submission the
// driver empties the graphics chip's cache, provided that some memory of the CPU-cached type exists (batch_l2_invalidate;
// class 2 in native_ctx_prepare_batch). The Vulkan bridge keeps a little of it for this reason.
//
// BG3_GPU_CACHE=0 leaves the driver as it is.
#include "../os/vulkan.h"
#include <stdio.h>
#include <stdlib.h>
#include <switch.h>
#include <switch2/services/gsv.h>

static __thread int t_game;
static u32 g_ranges[256]; // what is mapped this way: an image in it gets a mapping of its own later
static int g_count;
static Mutex g_lock;

static int enabled(void) {
    static int on = -1;
    if (on < 0) on = !getenv("BG3_GPU_CACHE") || atoi(getenv("BG3_GPU_CACHE"));
    return on;
}
int plat_vk_gpu_cached(int on) {
    t_game = on;
    return enabled();
}
static int wanted(u32 range) {
    if (!enabled()) return 0;
    mutexLock(&g_lock);
    int i = 0;
    while (i < g_count && g_ranges[i] != range) i++;
    int known = i < g_count;
    if (!known && t_game && g_count < (int)(sizeof g_ranges / sizeof *g_ranges)) g_ranges[g_count++] = range, known = 1;
    mutexUnlock(&g_lock);
    return known;
}
// The number of a range that is gone can come back for another one.
Result __real_gsvGpuUnregisterMemory(GsvGpu *g, u32 range, u32 slot);
Result __wrap_gsvGpuUnregisterMemory(GsvGpu *g, u32 range, u32 slot) {
    mutexLock(&g_lock);
    for (int i = 0; i < g_count; i++)
        if (g_ranges[i] == range) {
            g_ranges[i] = g_ranges[--g_count];
            break;
        }
    mutexUnlock(&g_lock);
    return __real_gsvGpuUnregisterMemory(g, range, slot);
}
Result __real_gsvGpuMap(GsvGpu *g, const GsvGpuMapping *m, u32 slot, u8 *kind);
Result __wrap_gsvGpuMap(GsvGpu *g, const GsvGpuMapping *m, u32 slot, u8 *kind) {
    if (m->gpu_cacheable || !wanted(m->range_id)) return __real_gsvGpuMap(g, m, slot, kind);
    GsvGpuMapping cached = *m;
    cached.gpu_cacheable = true;
    Result rc = __real_gsvGpuMap(g, &cached, slot, kind);
    fprintf(stderr, "[vk] %llu KiB of range %u are cached by the graphics chip: 0x%x\n", (unsigned long long)m->size >> 10, m->range_id, rc);
    return R_SUCCEEDED(rc) ? rc : __real_gsvGpuMap(g, m, slot, kind);
}
