// Lets the graphics chip keep the game's models in its cache.
//
// The driver (libouncevk) maps all memory that the CPU can write to, unless it's in the CPU's cache too, so that the graphics
// chip reads every byte from the main memory. The game keeps its vertices and indices in such memory, and drew only 40 to 80
// million triangles per second. Writes by the CPU don't need that: they go past its own cache, and before each submission the
// driver empties the graphics chip's cache, provided that some memory of the CPU-cached type exists (batch_l2_invalidate;
// class 2 in native_ctx_prepare_batch). The Vulkan bridge keeps a little of it for this reason.
//
// BG3_GPU_CACHE=0 leaves the driver as it is.
//
// The other way round for memory that the CPU caches, too: the driver lets the graphics chip cache all of that, but since tools/patch_driver.py
// its commands are in there. The chip fetches those ahead, before it has run the one at the beginning of each batch that empties its cache. So for a block that
// was used before it could run what had been in it then, and stopped (logs 492 to 508: one of three starts, while loading Act 3). Now it reads
// them from the main memory, as it did before that change; vkEndCommandBuffer has written them there.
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
// Which CPU memory a range is
enum { RANGES = 4096 };
static struct { u32 range; u64 at; } g_memory[RANGES];
static int g_memories;
Result __real_gsvGpuRegisterMemory(GsvGpu *g, u64 at, u64 size, u8 client, u32 *range);
Result __wrap_gsvGpuRegisterMemory(GsvGpu *g, u64 at, u64 size, u8 client, u32 *range) {
    const Result rc = __real_gsvGpuRegisterMemory(g, at, size, client, range);
    if (R_FAILED(rc)) return rc;
    mutexLock(&g_lock);
    if (g_memories < RANGES) g_memory[g_memories].range = *range, g_memory[g_memories++].at = at;
    mutexUnlock(&g_lock);
    return rc;
}
static int cpu_caches(u32 range) { // the driver has made the others uncached by the time it maps them
    u64 at = 0;
    mutexLock(&g_lock);
    for (int i = 0; i < g_memories && !at; i++) if (g_memory[i].range == range) at = g_memory[i].at;
    mutexUnlock(&g_lock);
    MemoryInfo m;
    u32 page;
    return at && R_SUCCEEDED(svcQueryMemory(&m, &page, at)) && !(m.attr & MemAttr_IsUncached);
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
    for (int i = 0; i < g_memories; i++)
        if (g_memory[i].range == range) {
            g_memory[i] = g_memory[--g_memories];
            break;
        }
    mutexUnlock(&g_lock);
    return __real_gsvGpuUnregisterMemory(g, range, slot);
}
Result __real_gsvGpuMap(GsvGpu *g, const GsvGpuMapping *m, u32 slot, u8 *kind);
Result __wrap_gsvGpuMap(GsvGpu *g, const GsvGpuMapping *m, u32 slot, u8 *kind) {
    if (m->gpu_cacheable && cpu_caches(m->range_id)) {
        GsvGpuMapping plain = *m;
        plain.gpu_cacheable = false;
        const Result rc = __real_gsvGpuMap(g, &plain, slot, kind);
        fprintf(stderr, "[vk] %llu KiB of range %u are cached by the processor only: 0x%x\n", (unsigned long long)m->size >> 10, m->range_id, rc);
        return rc;
    }
    if (m->gpu_cacheable || !wanted(m->range_id)) return __real_gsvGpuMap(g, m, slot, kind);
    GsvGpuMapping cached = *m;
    cached.gpu_cacheable = true;
    Result rc = __real_gsvGpuMap(g, &cached, slot, kind);
    fprintf(stderr, "[vk] %llu KiB of range %u are cached by the graphics chip: 0x%x\n", (unsigned long long)m->size >> 10, m->range_id, rc);
    return R_SUCCEEDED(rc) ? rc : __real_gsvGpuMap(g, m, slot, kind);
}
