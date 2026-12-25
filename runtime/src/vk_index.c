// Models whose triangles are in a better order. A third to a half of the time of a frame goes into computing vertices, and the
// game's models have many of them computed twice (index_order.c). The game gives nearly every model an index buffer of its own
// and draws all of it at once. A thread copies such a buffer some frames after its first draw, puts it in order, and from then
// on draws use the copy. It is dropped when the game destroys the buffer: by then the graphics chip is done with it, too.
//
// The game writes its buffers through mapped memory, which nobody tells us. So the thread reads each one again before its copy
// is used, and now and then afterwards; one that has changed is never touched again.
//
// Only pipelines for which the order can't matter use the copies: lists of triangles, without blending.
// BG3_INDEX_ORDER=0 turns all of this off.
#include "vk_index.h"
#include "index_order.h"
#include "../../platform/os/os.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BUCKETS = 4096, SMALLEST = 600, PIPES = 1 << 16, MEMORIES = 4096, BLOCK = 16 << 20, BLOCKS = 4, UNIT = 1024, PIECE = 1 << 15 };
enum { NEW, SORTED, READY, LEAVE };
typedef struct Indices {
    struct Indices *next; // in its bucket, or among the free ones
    uint64_t buffer, memory, at, size, hash;
    uint32_t count, serial, first_frame, sorted_frame, before, after;
    uint64_t drawn; // indices, to begin with what matters most
    int state, block;
    uint32_t place; // in the block, in bytes
    uint8_t bytes;
} Indices;

static Indices *g_bucket[BUCKETS], *g_free;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER; // everything here but the fields that the draws use
static struct { uint64_t memory; const uint8_t *start; } g_memory[MEMORIES];
static struct { VkBuffer buffer; uint8_t *start; uint8_t used[BLOCK / UNIT]; } g_block[BLOCKS];
static uint64_t g_pipe[PIPES]; // the handle, its lowest bit for "any order"
static uint32_t g_frame, g_serial;
static VkDevice g_dev;
static PFN_vkGetDeviceProcAddr g_gdpa;
static VkPhysicalDeviceMemoryProperties g_types;
static PFN_vkCmdBindIndexBuffer g_bind;

int bg3_vk_index_on(void) {
    static int on = -1;
    if (on < 0) on = !getenv("BG3_INDEX_ORDER") || atoi(getenv("BG3_INDEX_ORDER"));
    return on;
}
static uint32_t hash_of(uint64_t h) { return (uint32_t)((h ^ h >> 33) * 0xff51afd7ed558ccdull >> 40); }
static Indices *find(uint64_t buffer) {
    Indices *x = g_bucket[hash_of(buffer) % BUCKETS];
    while (x && x->buffer != buffer) x = x->next;
    return x;
}

// ---- What the game makes
void bg3_vk_index_made(VkBuffer b, const VkBufferCreateInfo *info) {
    if (!bg3_vk_index_on() || !(info->usage & VK_BUFFER_USAGE_INDEX_BUFFER_BIT) || info->size < SMALLEST * 2 || info->size > BLOCK / 2) return;
    pthread_mutex_lock(&g_lock);
    Indices *x = g_free;
    if (x) g_free = x->next;
    else x = malloc(sizeof *x);
    if (x) {
        Indices **bucket = &g_bucket[hash_of((uint64_t)b) % BUCKETS];
        *x = (Indices){.next = *bucket, .buffer = (uint64_t)b, .size = info->size, .serial = ++g_serial, .block = -1};
        *bucket = x;
    }
    pthread_mutex_unlock(&g_lock);
}
static void drop_copy(Indices *x) {
    if (x->block >= 0) memset(g_block[x->block].used + x->place / UNIT, 0, ((size_t)x->count * x->bytes + UNIT - 1) / UNIT);
    x->block = -1;
}
void bg3_vk_index_gone(VkBuffer b) {
    if (!bg3_vk_index_on() || !b) return;
    pthread_mutex_lock(&g_lock);
    Indices **p = &g_bucket[hash_of((uint64_t)b) % BUCKETS];
    while (*p && (*p)->buffer != (uint64_t)b) p = &(*p)->next;
    Indices *x = *p;
    if (x) *p = x->next, drop_copy(x), x->buffer = 0, x->serial = 0, x->next = g_free, g_free = x;
    pthread_mutex_unlock(&g_lock);
}
void bg3_vk_index_placed(VkBuffer b, VkDeviceMemory m, VkDeviceSize at) {
    if (!bg3_vk_index_on()) return;
    pthread_mutex_lock(&g_lock);
    Indices *x = find((uint64_t)b);
    if (x) x->memory = (uint64_t)m, x->at = at;
    pthread_mutex_unlock(&g_lock);
}
void bg3_vk_index_mapped(VkDeviceMemory m, void *start) {
    if (!bg3_vk_index_on() || !m) return;
    pthread_mutex_lock(&g_lock);
    int i = 0, room = -1;
    for (; i < MEMORIES && g_memory[i].memory != (uint64_t)m; i++) if (room < 0 && !g_memory[i].memory) room = i;
    if (i == MEMORIES) i = room;
    if (i >= 0) g_memory[i].memory = start ? (uint64_t)m : 0, g_memory[i].start = start;
    pthread_mutex_unlock(&g_lock);
}
static const uint8_t *start_of(uint64_t memory) {
    for (int i = 0; memory && i < MEMORIES; i++) if (g_memory[i].memory == memory) return g_memory[i].start;
    return NULL;
}

// ---- Pipelines
void bg3_vk_index_pipeline(VkPipeline p, const VkGraphicsPipelineCreateInfo *in) {
    if (!bg3_vk_index_on() || !p) return;
    const VkPipelineInputAssemblyStateCreateInfo *a = in->pInputAssemblyState;
    int any = a && a->topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST && !a->primitiveRestartEnable && !in->pTessellationState &&
              in->pDepthStencilState && in->pDepthStencilState->depthTestEnable; // without one the last triangle would win
    for (uint32_t i = 0; any && in->pColorBlendState && i < in->pColorBlendState->attachmentCount; i++)
        any = !in->pColorBlendState->pAttachments[i].blendEnable;
    for (uint32_t i = 0; any && i < in->stageCount; i++) any = in->pStages[i].stage == VK_SHADER_STAGE_VERTEX_BIT || in->pStages[i].stage == VK_SHADER_STAGE_FRAGMENT_BIT;
    for (uint32_t i = 0; any && in->pDynamicState && i < in->pDynamicState->dynamicStateCount; i++) {
        const VkDynamicState d = in->pDynamicState->pDynamicStates[i];
        any = d != VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY && d != VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE && d != VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT &&
              d != VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE;
    }
    const uint64_t h = (uint64_t)p << 1; // the highest bit of an address says nothing
    pthread_mutex_lock(&g_lock);
    for (uint32_t i = 0, k = hash_of(h); i < 64; i++) {
        uint64_t *e = &g_pipe[(k + i) % PIPES];
        if (*e && (*e & ~1ull) != h) continue;
        __atomic_store_n(e, h | (uint64_t)any, __ATOMIC_RELEASE);
        break;
    }
    pthread_mutex_unlock(&g_lock);
}
int bg3_vk_index_any_order(VkPipeline p) {
    const uint64_t h = (uint64_t)p << 1;
    for (uint32_t i = 0, k = hash_of(h); i < 64; i++) {
        const uint64_t e = __atomic_load_n(&g_pipe[(k + i) % PIPES], __ATOMIC_ACQUIRE);
        if ((e & ~1ull) == h || !e) return (int)(e & 1);
    }
    return 0;
}

// ---- Drawing
void bg3_vk_index_bind(IndexState *s, VkBuffer b, VkDeviceSize at, VkIndexType type) {
    s->ours = 0, s->of = NULL, s->bytes = type == VK_INDEX_TYPE_UINT32 ? 4 : type == VK_INDEX_TYPE_UINT16 ? 2 : 0;
    if (at || !s->bytes) return;
    pthread_mutex_lock(&g_lock);
    s->of = find((uint64_t)b);
    pthread_mutex_unlock(&g_lock);
}
// With a count of 0: the game's own indices, for draws that aren't seen here.
void bg3_vk_index_draw(IndexState *s, VkCommandBuffer cb, uint32_t count, uint32_t instances, uint32_t first) {
    Indices *x = s->of;
    if (!x) return;
    int ours = 0;
    if (s->any_order && !first && count >= SMALLEST) {
        const int state = __atomic_load_n(&x->state, __ATOMIC_ACQUIRE);
        if (state == READY) ours = count == x->count && s->bytes == x->bytes;
        else if (state == NEW) {
            uint32_t none = 0;
            if ((uint64_t)count * s->bytes <= x->size && __atomic_compare_exchange_n(&x->count, &none, count, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
                x->bytes = s->bytes;
                __atomic_store_n(&x->first_frame, __atomic_load_n(&g_frame, __ATOMIC_RELAXED) + 1, __ATOMIC_RELEASE);
            }
            __atomic_fetch_add(&x->drawn, (uint64_t)count * instances, __ATOMIC_RELAXED);
        }
    }
    if (ours == s->ours) return;
    s->ours = (uint8_t)ours;
    g_bind(cb, ours ? g_block[x->block].buffer : (VkBuffer)x->buffer, ours ? x->place : 0, s->bytes == 4 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
}

// ---- The thread
// Copies what the game wrote, in pieces, so that nobody waits long for the lock. Returns 0 if it is gone or can't be read.
static int read_game(Indices *x, uint32_t serial, uint8_t *to, uint64_t *hash) {
    const uint32_t size = x->count * x->bytes;
    uint64_t h = 1469598103934665603ull;
    for (uint32_t at = 0; at < size;) {
        const uint32_t n = size - at < PIECE ? size - at : PIECE;
        pthread_mutex_lock(&g_lock);
        const uint8_t *start = x->serial == serial ? start_of(x->memory) : NULL;
        if (start) memcpy(to + at, start + x->at + at, n);
        pthread_mutex_unlock(&g_lock);
        if (!start) return 0;
        for (uint32_t i = 0; i + 8 <= n; i += 8) {
            uint64_t w;
            memcpy(&w, to + at + i, 8);
            h = (h ^ w) * 1099511628211ull, h ^= h >> 29;
        }
        at += n;
    }
    *hash = h;
    return 1;
}
static int new_block(int i) {
#define DEV(n) PFN_##n n = (PFN_##n)g_gdpa(g_dev, #n)
    DEV(vkCreateBuffer); DEV(vkGetBufferMemoryRequirements); DEV(vkBindBufferMemory); DEV(vkMapMemory); DEV(vkDestroyBuffer); DEV(vkFreeMemory);
    const VkBufferCreateInfo info = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = BLOCK, .usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT};
    VkBuffer b = VK_NULL_HANDLE;
    VkDeviceMemory m = VK_NULL_HANDLE;
    void *start = NULL;
    if (vkCreateBuffer(g_dev, &info, NULL, &b)) return 0;
    VkMemoryRequirements need;
    vkGetBufferMemoryRequirements(g_dev, b, &need);
    const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (int pass = 0; pass < 2 && !m; pass++) // first the kind that the game uses, too: not in the CPU's cache
        for (uint32_t t = 0; t < g_types.memoryTypeCount && !m; t++) {
            const VkMemoryPropertyFlags f = g_types.memoryTypes[t].propertyFlags;
            if (!(need.memoryTypeBits >> t & 1) || (f & want) != want || (!pass && f & VK_MEMORY_PROPERTY_HOST_CACHED_BIT)) continue;
            const VkMemoryAllocateInfo a = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = need.size, .memoryTypeIndex = t};
            if (bg3_vk_alloc_for_models(g_dev, &a, &m)) m = VK_NULL_HANDLE;
        }
    if (!m || vkBindBufferMemory(g_dev, b, m, 0) || vkMapMemory(g_dev, m, 0, VK_WHOLE_SIZE, 0, &start)) {
        vkDestroyBuffer(g_dev, b, NULL);
        if (m) vkFreeMemory(g_dev, m, NULL);
        return 0;
    }
    g_block[i].buffer = b, g_block[i].start = start;
    return 1;
}
static int find_room(uint32_t size, int *block, uint32_t *place) { // with the lock
    const uint32_t units = (size + UNIT - 1) / UNIT;
    for (int b = 0; b < BLOCKS && g_block[b].start; b++)
        for (uint32_t i = 0, free = 0; i < BLOCK / UNIT; i++) {
            free = g_block[b].used[i] ? 0 : free + 1;
            if (free < units) continue;
            *block = b, *place = (i + 1 - units) * UNIT;
            memset(g_block[b].used + i + 1 - units, 1, units);
            return 1;
        }
    return 0;
}
static void leave(Indices *x, uint32_t serial) {
    pthread_mutex_lock(&g_lock);
    if (x->serial == serial) __atomic_store_n(&x->state, LEAVE, __ATOMIC_RELEASE); // its copy stays until the buffer goes: it may be in use
    pthread_mutex_unlock(&g_lock);
}
static void sort_one(Indices *x, uint32_t serial, uint8_t *in, uint8_t *out) {
    uint64_t hash;
    uint32_t before, after;
    const uint32_t size = x->count * x->bytes;
    if (!read_game(x, serial, in, &hash) || !bg3_index_order(in, out, x->count, x->bytes, &before, &after)) {
        leave(x, serial);
        return;
    }
    int block = -1;
    uint32_t place = 0;
    pthread_mutex_lock(&g_lock);
    int room = find_room(size, &block, &place);
    pthread_mutex_unlock(&g_lock);
    int b = 0;
    while (b < BLOCKS && g_block[b].start) b++;
    if (!room && b < BLOCKS && new_block(b)) {
        pthread_mutex_lock(&g_lock);
        room = find_room(size, &block, &place);
        pthread_mutex_unlock(&g_lock);
    }
    if (room) memcpy(g_block[block].start + place, out, size);
    pthread_mutex_lock(&g_lock);
    if (room && x->serial == serial) {
        x->block = block, x->place = place, x->hash = hash, x->before = before, x->after = after;
        x->sorted_frame = __atomic_load_n(&g_frame, __ATOMIC_RELAXED);
        __atomic_store_n(&x->state, SORTED, __ATOMIC_RELEASE);
    } else if (room) memset(g_block[block].used + place / UNIT, 0, (size + UNIT - 1) / UNIT);
    pthread_mutex_unlock(&g_lock);
    if (!room) leave(x, serial);
}
static void worker(void *unused) {
    (void)unused;
    os_thread_name("model order");
    uint8_t *in = malloc(BLOCK / 2), *out = malloc(BLOCK / 2);
    uint32_t changed = 0, sweep = 0;
    uint64_t busy = 0, told = 0, last_done = 0, last_check = 0;
    while (in && out) {
        // The next one to do: new ones by how much they are drawn, then those whose copies are waiting, then a look at old ones.
        Indices *best = NULL, *again = NULL;
        const uint32_t frame = __atomic_load_n(&g_frame, __ATOMIC_RELAXED);
        uint32_t serial = 0, again_serial = 0, ready = 0, waiting = 0, left = 0;
        uint64_t before = 0, after = 0, bytes = 0, now = os_monotonic_ns();
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < BUCKETS; i++)
            for (Indices *x = g_bucket[i]; x; x = x->next) {
                const uint32_t first = __atomic_load_n(&x->first_frame, __ATOMIC_ACQUIRE);
                if (x->state == NEW && first && frame > first + 4) {
                    waiting++;
                    if (!best || best->state == SORTED || x->drawn > best->drawn) best = x, serial = x->serial;
                }
                if (x->state == SORTED) {
                    waiting++;
                    if (!best && frame > x->sorted_frame + 30) best = x, serial = x->serial;
                }
                if (x->state == READY) {
                    ready++, before += x->before, after += x->after, bytes += (uint64_t)x->count * x->bytes;
                    if (x->serial > sweep && (!again || x->serial < again_serial)) again = x, again_serial = x->serial;
                }
                left += x->state == LEAVE;
            }
        pthread_mutex_unlock(&g_lock);
        const uint64_t done = (uint64_t)ready << 32 | left;
        if (done != last_done && now - told > 5000000000ull) {
            fprintf(stderr, "[index] %u models in a better order (%u left as they are, %u waiting, %u changed): %.2f million vertices instead of %.2f to draw each once; %llu KiB, %llu ms of work\n",
                    ready, left, waiting, changed, (double)after / 1e6, (double)before / 1e6, (unsigned long long)bytes >> 10, (unsigned long long)(busy / 1000000));
            told = now, last_done = done;
        }
        if (best && best->state == NEW) sort_one(best, serial, in, out);
        else if (best || (again && now - last_check > 50000000)) {
            Indices *x = best ? best : again;
            if (!best) serial = again_serial, sweep = again_serial, last_check = now;
            uint64_t hash;
            if (!read_game(x, serial, in, &hash)) leave(x, serial);
            else {
                pthread_mutex_lock(&g_lock);
                if (x->serial == serial) {
                    changed += hash != x->hash;
                    __atomic_store_n(&x->state, hash == x->hash ? READY : LEAVE, __ATOMIC_RELEASE);
                }
                pthread_mutex_unlock(&g_lock);
            }
        } else if (!again) sweep = 0;
        // Half of the time is for the game.
        const uint64_t took = os_monotonic_ns() - now;
        busy += took;
        os_sleep_ns(best ? took + 1000000 : 50000000);
    }
    free(in), free(out);
}
void bg3_vk_index_device(PFN_vkGetInstanceProcAddr gipa, PFN_vkGetDeviceProcAddr gdpa, VkInstance instance, VkPhysicalDevice gpu, VkDevice dev) {
    if (!bg3_vk_index_on() || g_dev) return;
    g_dev = dev, g_gdpa = gdpa;
    g_bind = (PFN_vkCmdBindIndexBuffer)gdpa(dev, "vkCmdBindIndexBuffer");
    PFN_vkGetPhysicalDeviceMemoryProperties get = (PFN_vkGetPhysicalDeviceMemoryProperties)gipa(instance, "vkGetPhysicalDeviceMemoryProperties");
    if (get) get(gpu, &g_types);
    if (!g_bind || !get || os_thread_start(worker, NULL, 0x10000)) fprintf(stderr, "[index] models stay as they are\n");
}
void bg3_vk_index_frame(void) { __atomic_fetch_add(&g_frame, 1, __ATOMIC_RELAXED); }
