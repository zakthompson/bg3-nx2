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
//
// All of it is kept in a file (order_cache.c): a loaded save has some 650 models to do, which take 10 seconds of a core.
//
// Shadow maps get models with fewer triangles (shadow_model.c): half of a frame's triangles went into them, over a million into
// maps of 256 pixels. That is for pipelines that take nothing but the position from a vertex and are used in a pass that
// draws a shadow map. Those that cut holes with a texture read its coordinates, too, and sometimes a color that blends textures; they
// get models on which the texture stays in its place (BG3_SHADOW_HOLES=0: they keep their own; BG3_AB=holes:<s>: in turns). Act 3 draws most of its walls that way.
// Characters keep their models, as the graphics chip computes their positions. The vertex buffer is watched like the index buffer.
// BG3_INDEX_STATS=1: how many of the triangles in shadow maps are drawn with which model, and why not with a simpler one.
// BG3_SHADOW_MODELS=<mm> is how far the surface may move, on average around a vertex; 0 leaves the shadows as they are.
#include "vk_index.h"
#include "depth_pass.h"
#include "index_order.h"
#include "order_cache.h"
#include "shadow_model.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BUCKETS = 1 << 15, SMALLEST = 600, PIPES = 1 << 16, MEMORIES = 4096, BLOCK = 16 << 20, BLOCKS = 4, UNIT = 1024, PIECE = 1 << 15 };
// BUCKETS: Act 3 has 18,600 buffers. In 4096 lists a search went past 3.1 of them on average, each a miss in the cache.
enum { NEW, SORTED, READY, LEAVE }; // for shadows NEW means that nobody asked yet, and WANTED that it can be made
enum { WANTED = LEAVE + 1 };
typedef struct Indices {
    struct Indices *next; // in its bucket, or among the free ones
    uint64_t buffer, memory, at, size, hash;
    uint32_t count, serial, first_frame, sorted_frame, before, after;
    uint64_t drawn; // indices, to begin with what matters most
    int state, block, why; // why: a reason, if the shadow is left as it is
    uint32_t place; // in the block, in bytes
    uint8_t bytes;
    struct Shadow {
        int state, block;
        uint32_t place, count, sorted_frame, before, after;
        uint64_t about;
        int32_t vertex; // is added to each index
        float scale; // the largest seen
        uint64_t buffer, at, hash, drawn; // the vertices
        uint64_t indices; // the hash of what it was made of
        uint32_t serial;
        struct Indices *next; // with the same vertex buffer
    } shadow;
    struct Indices *users; // of a vertex buffer: whose shadow models have its vertices
    const uint8_t *start; // where the processor finds it; right if start_known is g_mappings
    uint32_t start_known;
} Indices; // also stands for a vertex buffer, with only the first few fields

static Indices *g_bucket[BUCKETS], *g_free;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER; // everything here but the fields that the draws use
static struct { uint64_t memory; const uint8_t *start; } g_memory[MEMORIES];
static struct { VkBuffer buffer; uint8_t *start; uint8_t used[BLOCK / UNIT]; } g_block[BLOCKS];
static uint64_t g_pipe[PIPES];
static uint64_t g_about[PIPES]; // of the pipeline at the same place
static uint32_t g_frame, g_serial, g_mappings = 1; // the last: counts what was mapped and unmapped
static int g_no_holes; // asked once per frame, as asking takes a while
static VkDevice g_dev;
static PFN_vkGetDeviceProcAddr g_gdpa;
static VkPhysicalDeviceMemoryProperties g_types;
static PFN_vkCmdBindIndexBuffer g_bind;

int bg3_vk_index_on(void) {
    static int on = -1;
    if (on < 0) on = !getenv("BG3_INDEX_ORDER") || atoi(getenv("BG3_INDEX_ORDER"));
    return on;
}
static int holes_too(void) {
    static int on = -1;
    if (on < 0) on = !getenv("BG3_SHADOW_HOLES") || atoi(getenv("BG3_SHADOW_HOLES"));
    return on;
}
// ---- What shadow maps are drawn with (BG3_INDEX_STATS)
enum { SIMPLER, WAITS, CHANGED, NO_GAIN, NO_ROOM, UNREAD, OTHER_VERTICES, OTHER_PART, SMALL, HOLES, NOT_KNOWN, REASONS };
static const char *const g_reason[REASONS] = {"simpler", "not yet", "changed", "no gain", "no room", "unreadable", "other vertices", "a part", "small", "not only positions", "unknown buffer"};
enum { MAPS = 3 }; // the sun's, large ones of lamps, small ones: IndexState.shadow - 1
static const char *const g_map[MAPS] = {"1024", "2048", "small"};
static uint64_t g_stat[MAPS][REASONS], g_stat_draws[MAPS][REASONS], g_stat_saved[MAPS];
static uint64_t g_followed, g_not_followed; // binds that came as in the last frame, and others (BG3_BIND_AHEAD)
static int stats_on(void) {
    static int on = -1;
    if (on < 0) on = getenv("BG3_INDEX_STATS") && atoi(getenv("BG3_INDEX_STATS"));
    return on;
}
enum { KINDS = 128 };
static uint64_t g_kind[KINDS]; // indices drawn into shadow maps with each kind of vertices that nothing is made simpler for
static void stat(int map, int why, uint64_t indices, uint64_t saved) {
    map = (map - 1) % MAPS;
    __atomic_fetch_add(&g_stat[map][why], indices, __ATOMIC_RELAXED), __atomic_fetch_add(&g_stat_draws[map][why], 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_stat_saved[map], saved, __ATOMIC_RELAXED);
}
static uint64_t g_others[2][2]; // outside of shadow maps: indices and draws of [1] things with a matrix, [0] figures and what else has none
static void tell_stats(void) {
    static uint64_t told;
    static uint32_t since;
    const uint64_t now = os_monotonic_ns();
    const uint32_t frame = __atomic_load_n(&g_frame, __ATOMIC_RELAXED), frames = frame - since;
    if (!stats_on() || now - told < 10000000000ull || !frames) return;
    char text[700];
    for (int m = 0; m < MAPS; m++) {
        int n = snprintf(text, sizeof text, "[index] shadow maps, %s, thousands of triangles (draws) per frame: %.0f saved", g_map[m], (double)__atomic_exchange_n(&g_stat_saved[m], 0, __ATOMIC_RELAXED) / 3e3 / frames);
        for (int i = 0; i < REASONS && n < (int)sizeof text; i++) {
            const double k = (double)__atomic_exchange_n(&g_stat[m][i], 0, __ATOMIC_RELAXED) / 3e3 / frames, d = (double)__atomic_exchange_n(&g_stat_draws[m][i], 0, __ATOMIC_RELAXED) / frames;
            if (d > 0) n += snprintf(text + n, sizeof text - (size_t)n, ", %s %.0f (%.0f)", g_reason[i], k, d);
        }
        if (told) fprintf(stderr, "%s\n", text);
    }
    if (told) {
        double v[4];
        for (int i = 0; i < 4; i++) v[i] = (double)__atomic_exchange_n(&g_others[i / 2][i % 2], 0, __ATOMIC_RELAXED) / (i % 2 ? 1 : 3e3) / frames;
        fprintf(stderr, "[index] other passes, thousands of triangles (draws) per frame: things %.0f (%.0f), figures and others %.0f (%.0f)\n", v[2], v[3], v[0], v[1]);
    }
    char kinds[900];
    int at = 0;
    for (int i = 0; i < KINDS && at < 860; i++) {
        const double k = (double)__atomic_exchange_n(&g_kind[i], 0, __ATOMIC_RELAXED) / 3e3 / frames;
        if (k >= 1) at += snprintf(kinds + at, sizeof kinds - (size_t)at, " %d: %.0f", i, k);
    }
    if (told && at) fprintf(stderr, "[index] of that, by kind:%s\n", kinds);
    uint64_t known = 0, looks = 0, longest = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < BUCKETS; i++) {
        uint64_t n = 0;
        for (const Indices *x = g_bucket[i]; x; x = x->next) looks += ++n;
        known += n;
        if (n > longest) longest = n;
    }
    pthread_mutex_unlock(&g_lock);
    const uint64_t right = __atomic_exchange_n(&g_followed, 0, __ATOMIC_RELAXED), wrong = __atomic_exchange_n(&g_not_followed, 0, __ATOMIC_RELAXED);
    if (right + wrong) fprintf(stderr, "[index] in the order of the last frame: %.1f%% of the binds in both large passes\n", 100. * (double)right / (double)(right + wrong));
    fprintf(stderr, "[index] %llu buffers known in %d lists; %.2f looked at to find one on average, %llu at most\n", (unsigned long long)known, BUCKETS, known ? (double)looks / (double)known : 0, (unsigned long long)longest);
    told = now, since = frame;
}
static float shadow_error(void) { // in metres, the game's unit
    static int mm = -1;
    if (mm < 0) mm = getenv("BG3_SHADOW_MODELS") ? atoi(getenv("BG3_SHADOW_MODELS")) : 40;
    return (float)mm / 1000;
}
static uint32_t hash_of(uint64_t h) { return (uint32_t)((h ^ h >> 33) * 0xff51afd7ed558ccdull >> 40); }
static Indices *find(uint64_t buffer) {
    Indices *x = g_bucket[hash_of(buffer) % BUCKETS];
    while (x && x->buffer != buffer) x = x->next;
    return x;
}

// Every thread that records draws looks for an index buffer before nearly each of them. With the lock they wait for each other all the
// time. With BG3_QUICK_BIND=1 (and BG3_AB=bind:<s> in turns) they look without it: g_changes is odd while the lists change, and
// another number afterwards; if it is the same before and after the search, nothing has changed meanwhile and what was found is right.
// Else they look again with the lock. What is taken out of the lists is never freed, only used again, so a search that is led
// astray reads old numbers but nothing foreign.
static uint32_t g_changes;
static int g_quick;
// Most of the time goes into waiting for memory: for the list, for what is known of the buffer, and in depth_pass.c for what is known of the model. But
// the game draws nearly the same things in the same order in each frame. So with BG3_BIND_AHEAD=1 the two passes that draw most are written down, and
// what came two draws later in the last frame is fetched already. If something else comes, it is looked for a little further on in what was written
// down, and otherwise as always. With BG3_AB=ahead:<s> in turns.
enum { BOUND = 4096, NEARBY = 12 };
typedef struct { Indices *x; uint64_t buffer, model; } Bound;
static struct { Bound of[2][BOUND]; uint32_t n[2], now, frame; } g_order[2]; // now: which of the two is being written
static int g_ahead;
static void change_begins(void) { // with the lock
    __atomic_store_n(&g_changes, g_changes + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
}
static void change_ends(void) { __atomic_store_n(&g_changes, g_changes + 1, __ATOMIC_RELEASE); }
static int find_without_lock(uint64_t buffer, Indices **found) { // 0: something was changing
    const uint32_t before = __atomic_load_n(&g_changes, __ATOMIC_ACQUIRE);
    if (before & 1) return 0;
    Indices *x = __atomic_load_n(&g_bucket[hash_of(buffer) % BUCKETS], __ATOMIC_ACQUIRE);
    for (int i = 0; x && __atomic_load_n(&x->buffer, __ATOMIC_RELAXED) != buffer; i++) {
        if (i == 256) return 0; // it may have been led in a circle
        x = __atomic_load_n(&x->next, __ATOMIC_ACQUIRE);
    }
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&g_changes, __ATOMIC_RELAXED) != before) return 0;
    *found = x;
    return 1;
}

// ---- What the game makes
void bg3_vk_index_made(VkBuffer b, const VkBufferCreateInfo *info) {
    const int indices = info->usage & VK_BUFFER_USAGE_INDEX_BUFFER_BIT && info->size >= SMALLEST * 2 && info->size <= BLOCK / 2;
    if (!bg3_vk_index_on() || !(indices || (info->usage & VK_BUFFER_USAGE_VERTEX_BUFFER_BIT && shadow_error() > 0) || info->usage & VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT)) return;
    pthread_mutex_lock(&g_lock);
    Indices *x = g_free;
    if (x) g_free = x->next;
    else x = malloc(sizeof *x);
    if (x) {
        Indices **bucket = &g_bucket[hash_of((uint64_t)b) % BUCKETS];
        change_begins();
        *x = (Indices){.next = *bucket, .buffer = (uint64_t)b, .size = info->size, .serial = ++g_serial, .block = -1, .shadow.block = -1};
        *bucket = x;
        change_ends();
    }
    pthread_mutex_unlock(&g_lock);
}
static void give_back(int block, uint32_t place, uint32_t size) { memset(g_block[block].used + place / UNIT, 0, ((size_t)size + UNIT - 1) / UNIT); }
static void drop_copies(Indices *x) {
    if (x->block >= 0) give_back(x->block, x->place, x->count * x->bytes);
    if (x->shadow.block >= 0) give_back(x->shadow.block, x->shadow.place, x->shadow.count * x->bytes);
    x->block = x->shadow.block = -1;
    // Its vertices, if they are still there, and those that used it as theirs.
    Indices *v = x->shadow.buffer ? find(x->shadow.buffer) : NULL;
    for (Indices **p = v && v->serial == x->shadow.serial ? &v->users : NULL; p && *p; p = &(*p)->shadow.next)
        if (*p == x) {
            *p = x->shadow.next;
            break;
        }
    for (Indices *u = x->users, *next; u; u = next) {
        next = u->shadow.next, u->shadow.next = NULL, u->shadow.serial = 0;
        u->why = CHANGED;
        __atomic_store_n(&u->shadow.state, LEAVE, __ATOMIC_RELEASE);
    }
    x->users = NULL;
}
void bg3_vk_index_gone(VkBuffer b) {
    if (!bg3_vk_index_on() || !b) return;
    pthread_mutex_lock(&g_lock);
    Indices **p = &g_bucket[hash_of((uint64_t)b) % BUCKETS];
    while (*p && (*p)->buffer != (uint64_t)b) p = &(*p)->next;
    Indices *x = *p;
    if (x) {
        change_begins();
        *p = x->next, drop_copies(x), x->buffer = 0, x->serial = 0, x->next = g_free, g_free = x;
        change_ends();
    }
    pthread_mutex_unlock(&g_lock);
}
void bg3_vk_index_placed(VkBuffer b, VkDeviceMemory m, VkDeviceSize at) {
    if (!bg3_vk_index_on()) return;
    pthread_mutex_lock(&g_lock);
    Indices *x = find((uint64_t)b);
    if (x) change_begins(), x->memory = (uint64_t)m, x->at = at, x->start_known = 0, change_ends();
    pthread_mutex_unlock(&g_lock);
}
void bg3_vk_index_mapped(VkDeviceMemory m, void *start) {
    if (!bg3_vk_index_on() || !m) return;
    pthread_mutex_lock(&g_lock);
    int i = 0, room = -1;
    for (; i < MEMORIES && g_memory[i].memory != (uint64_t)m; i++) if (room < 0 && !g_memory[i].memory) room = i;
    if (i == MEMORIES) i = room;
    if (i >= 0) change_begins(), g_memory[i].memory = start ? (uint64_t)m : 0, g_memory[i].start = start, g_mappings++, change_ends();
    pthread_mutex_unlock(&g_lock);
}
static const uint8_t *start_of(uint64_t memory) {
    for (int i = 0; memory && i < MEMORIES; i++) if (g_memory[i].memory == memory) return g_memory[i].start;
    return NULL;
}
void *bg3_vk_index_start(VkDeviceMemory m) {
    pthread_mutex_lock(&g_lock);
    const uint8_t *start = start_of((uint64_t)m);
    pthread_mutex_unlock(&g_lock);
    return (void *)(uintptr_t)start;
}

// ---- Pipelines
// Where a pipeline that needs nothing else from a vertex finds its position, and where the matrix of the instance is.
enum { ANY_ORDER = 1, POSITIONS = 2 };
#define ABOUT(binding, instance_binding, stride, offset, instance_stride) \
    (POSITIONS | (binding) << 2 | (instance_binding) << 5 | (stride) << 8 | (offset) << 16 | (uint32_t)(instance_stride) << 24)
// Also: that it reads texture coordinates (two halves) and perhaps a color (four bytes) from the same vertex, and where.
#define TEXTURE (1ull << 32)
#define COLOR (1ull << 33)
#define ALL_OF_IT (TEXTURE | COLOR | 0xffffull << 40)
static uint32_t texture_of(uint64_t about) { return about >> 40 & 255; }
static uint32_t color_of(uint64_t about) { return about >> 48 & 255; }
static uint32_t binding_of(uint64_t about) { return about >> 2 & 7; }
static uint32_t instance_binding_of(uint64_t about) { return about >> 5 & 7; }
static uint32_t stride_of(uint64_t about) { return about >> 8 & 255; }
static uint32_t offset_of(uint64_t about) { return about >> 16 & 255; }
static uint32_t instance_stride_of(uint64_t about) { return about >> 24 & 255; }
// Also, of any pipeline: where the matrix of the instance is.
#define PLACED (1ull << 34)
static uint32_t place_binding_of(uint64_t about) { return about >> 35 & 7; }
static uint32_t place_stride_of(uint64_t about) { return about >> 56 & 255; }
// Also, of one that draws the picture: where it finds the position, if there is only one thing that can be it. In bits that only TEXTURE uses otherwise.
#define BOXED (1ull << 38)
static uint32_t corner_binding_of(uint64_t about) { return about >> 40 & 7; }
static uint32_t corner_offset_of(uint64_t about) { return (uint32_t)(about >> 43 & 63) * 4; }
static uint32_t corner_stride_of(uint64_t about) { return (uint32_t)(about >> 49 & 63) * 4; }
static uint64_t cornered(const VkGraphicsPipelineCreateInfo *in) {
    const VkPipelineVertexInputStateCreateInfo *v = in->pVertexInputState;
    uint64_t found = 0;
    for (uint32_t i = 0; v && i < v->vertexAttributeDescriptionCount; i++) {
        const VkVertexInputAttributeDescription *a = &v->pVertexAttributeDescriptions[i];
        if (a->format != VK_FORMAT_R32G32B32_SFLOAT) continue;
        for (uint32_t k = 0; k < v->vertexBindingDescriptionCount; k++) {
            const VkVertexInputBindingDescription *b = &v->pVertexBindingDescriptions[k];
            if (b->binding != a->binding || b->inputRate != VK_VERTEX_INPUT_RATE_VERTEX) continue;
            if (found || b->binding >= 8 || b->stride > 252 || b->stride % 4 || a->offset % 4 || a->offset + 12 > b->stride) return 0;
            found = BOXED | (uint64_t)b->binding << 40 | (uint64_t)(a->offset / 4) << 43 | (uint64_t)(b->stride / 4) << 49;
        }
    }
    return found;
}
static uint64_t placed(const VkGraphicsPipelineCreateInfo *in) {
    const VkPipelineVertexInputStateCreateInfo *v = in->pVertexInputState;
    uint32_t rows = 0, binding = 8;
    for (uint32_t i = 0; v && i < v->vertexAttributeDescriptionCount; i++) {
        const VkVertexInputAttributeDescription *a = &v->pVertexAttributeDescriptions[i];
        if (a->format != VK_FORMAT_R32G32B32A32_SFLOAT || a->offset % 16 || a->offset >= 48) continue;
        for (uint32_t k = 0; k < v->vertexBindingDescriptionCount; k++) {
            const VkVertexInputBindingDescription *b = &v->pVertexBindingDescriptions[k];
            if (b->binding != a->binding || b->inputRate != VK_VERTEX_INPUT_RATE_INSTANCE || b->binding >= 8 || b->stride < 48 || b->stride > 255) continue;
            if (binding == 8) binding = b->binding;
            if (binding == b->binding) rows |= 1u << a->offset / 16;
            if (rows == 7) return PLACED | (uint64_t)binding << 35 | (uint64_t)b->stride << 56;
        }
    }
    return 0;
}
static uint64_t positions(const VkGraphicsPipelineCreateInfo *in) {
    const VkPipelineVertexInputStateCreateInfo *v = in->pVertexInputState;
    const VkVertexInputAttributeDescription *position = NULL, *texture = NULL, *color = NULL, *row[3] = {0};
    int others = 0;
    if (!v || (in->pColorBlendState && in->pColorBlendState->attachmentCount)) return 0;
    const VkVertexInputBindingDescription *of[8] = {0};
    for (uint32_t i = 0; i < v->vertexBindingDescriptionCount; i++) {
        const VkVertexInputBindingDescription *b = &v->pVertexBindingDescriptions[i];
        if (b->binding >= 8 || b->stride > 255) return 0;
        of[b->binding] = b;
    }
    for (uint32_t i = 0; i < v->vertexAttributeDescriptionCount; i++) {
        const VkVertexInputAttributeDescription *a = &v->pVertexAttributeDescriptions[i];
        if (a->binding >= 8 || !of[a->binding]) return 0;
        if (of[a->binding]->inputRate == VK_VERTEX_INPUT_RATE_VERTEX) {
            if (a->format == VK_FORMAT_R32G32B32_SFLOAT && !position) position = a;
            else if (a->format == VK_FORMAT_R16G16_SFLOAT && !texture) texture = a;
            else if (a->format == VK_FORMAT_R8G8B8A8_UNORM && !color) color = a;
            else if (a->format == VK_FORMAT_R16G16B16A16_SNORM) others = 1; // the normal, which only chooses between textures
            else return 0; // a packed position, or a character
        } else if (a->format == VK_FORMAT_R32G32B32A32_SFLOAT && a->offset % 16 == 0 && a->offset < 48) row[a->offset / 16] = a;
    }
    if (!position || !row[0] || !row[1] || !row[2] || row[1]->binding != row[0]->binding || row[2]->binding != row[0]->binding) return 0;
    if (position->offset > 255 || of[position->binding]->stride < position->offset + 12) return 0;
    if ((others || color) && !texture) return 0;
    uint64_t more = 0;
    if (texture) {
        const uint32_t stride = of[position->binding]->stride;
        if (!holes_too() || texture->binding != position->binding || texture->offset + 4 > stride || (color && (color->binding != position->binding || color->offset + 4 > stride))) return 0;
        more = TEXTURE | (uint64_t)texture->offset << 40 | (color ? COLOR | (uint64_t)color->offset << 48 : 0);
    }
    return more | ABOUT(position->binding, row[0]->binding, of[position->binding]->stride, position->offset, of[row[0]->binding]->stride);
}
// BG3_INDEX_STATS: what vertices look like in shadow maps that nothing is made simpler for, each kind once
static uint32_t tell_kind(const VkGraphicsPipelineCreateInfo *in, int any) { // its number, from 1; 0: none
    const VkPipelineVertexInputStateCreateInfo *v = in->pVertexInputState;
    static uint64_t told[KINDS];
    static int n;
    char text[600];
    int at = 0;
    uint64_t h = 1469598103934665603ull;
    if (!v || !in->pDepthStencilState || (in->pColorBlendState && in->pColorBlendState->attachmentCount)) return 0;
    at = snprintf(text, sizeof text, "%s", any ? "" : " in its own order,");
    for (uint32_t i = 0; i < v->vertexBindingDescriptionCount && at < 500; i++)
        at += snprintf(text + at, sizeof text - (size_t)at, " b%u:%u%s", v->pVertexBindingDescriptions[i].binding, v->pVertexBindingDescriptions[i].stride, v->pVertexBindingDescriptions[i].inputRate ? "/instance" : "");
    for (uint32_t i = 0; i < v->vertexAttributeDescriptionCount && at < 560; i++)
        at += snprintf(text + at, sizeof text - (size_t)at, " %u=f%d@%u+%u", v->pVertexAttributeDescriptions[i].location, (int)v->pVertexAttributeDescriptions[i].format, v->pVertexAttributeDescriptions[i].binding, v->pVertexAttributeDescriptions[i].offset);
    for (int i = 0; i < at; i++) h = (h ^ (uint8_t)text[i]) * 1099511628211ull;
    pthread_mutex_lock(&g_lock);
    int kind = 0, fresh = 0;
    while (kind < n && told[kind] != h) kind++;
    if (kind == n && n < KINDS - 1) told[n++] = h, fresh = 1;
    pthread_mutex_unlock(&g_lock);
    if (fresh) fprintf(stderr, "[index] only depth, not made simpler, kind %d:%s\n", kind + 1, text);
    return kind < KINDS - 1 ? (uint32_t)kind + 1 : 0;
}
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
    const uint64_t h = (uint64_t)p;
    uint64_t about = placed(in) | (any ? ANY_ORDER | positions(in) : 0);
    if (!(about & POSITIONS)) about |= cornered(in);
    if (stats_on() && !(about & POSITIONS)) about |= (uint64_t)tell_kind(in, any) << 8; // these bits are only used with POSITIONS
    pthread_mutex_lock(&g_lock);
    for (uint32_t i = 0, k = hash_of(h); i < 64; i++) {
        uint64_t *e = &g_pipe[(k + i) % PIPES];
        if (*e && *e != h) continue;
        __atomic_store_n(&g_about[(k + i) % PIPES], about, __ATOMIC_RELEASE);
        __atomic_store_n(e, h, __ATOMIC_RELEASE);
        break;
    }
    pthread_mutex_unlock(&g_lock);
}
uint64_t bg3_vk_index_about(VkPipeline p) {
    const uint64_t h = (uint64_t)p;
    for (uint32_t i = 0, k = hash_of(h); i < 64; i++) {
        const uint64_t e = __atomic_load_n(&g_pipe[(k + i) % PIPES], __ATOMIC_ACQUIRE);
        if (e == h) return __atomic_load_n(&g_about[(k + i) % PIPES], __ATOMIC_ACQUIRE);
        if (!e) return 0;
    }
    return 0;
}

// ---- Drawing
// BG3_PASS_TIME=1: how long the two passes take to record, for each index buffer that is bound; so it doesn't matter as much as in the time of a job how much there
// is to draw. With BG3_AB apart for each way: [1] without what BG3_AB=ahead leaves out, [2] draws, [3] both.
static struct { uint64_t ns, binds; uint32_t passes; } g_pass_time[2][4];
static int pass_time(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("BG3_PASS_TIME"); on = e && atoi(e) > 0; }
    return on;
}
void bg3_vk_index_pass_ends(IndexState *s) {
    if (!s->timed) return;
    const int way = (bg3_ab_off("ahead") ? 1 : 0) | (bg3_ab_off("draws") ? 2 : 0);
    __atomic_fetch_add(&g_pass_time[s->timed - 1][way].ns, os_monotonic_ns() - s->since, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_pass_time[s->timed - 1][way].binds, s->binds, __ATOMIC_RELAXED), __atomic_fetch_add(&g_pass_time[s->timed - 1][way].passes, 1, __ATOMIC_RELAXED);
    s->timed = 0;
}
static void tell_pass_time(void) { // with each frame
    static uint32_t frames;
    if (!pass_time() || ++frames % 300) return;
    for (int o = 0; o < 2; o++) {
        char line[400];
        int n = snprintf(line, sizeof line, "[pass] %s:", o ? "picture" : "depth");
        for (int w = 0; w < 4; w++) {
            const uint64_t ns = __atomic_exchange_n(&g_pass_time[o][w].ns, 0, __ATOMIC_RELAXED), binds = __atomic_exchange_n(&g_pass_time[o][w].binds, 0, __ATOMIC_RELAXED);
            const uint32_t passes = __atomic_exchange_n(&g_pass_time[o][w].passes, 0, __ATOMIC_RELAXED);
            if (binds) n += snprintf(line + n, sizeof line - (size_t)n, " way %d: %u passes, %.0f binds each, %.1f ns a bind;", w, passes, (double)binds / passes, (double)ns / (double)binds);
        }
        fprintf(stderr, "%s\n", line);
    }
}
void bg3_vk_index_pass(IndexState *s, int order) {
    s->order = 0, s->place = s->next = 0;
    if (pass_time()) s->timed = (uint8_t)order, s->binds = 0, s->since = os_monotonic_ns();
    if (!order || !__atomic_load_n(&g_ahead, __ATOMIC_RELAXED)) return;
    const uint32_t frame = __atomic_load_n(&g_frame, __ATOMIC_RELAXED) + 1;
    if (__atomic_exchange_n(&g_order[order - 1].frame, frame, __ATOMIC_ACQ_REL) == frame) return; // only the first of its kind in a frame
    const uint32_t now = __atomic_load_n(&g_order[order - 1].now, __ATOMIC_RELAXED) ^ 1;
    __atomic_store_n(&g_order[order - 1].n[now], 0, __ATOMIC_RELAXED), __atomic_store_n(&g_order[order - 1].now, now, __ATOMIC_RELEASE);
    s->order = (uint8_t)order;
}
void bg3_vk_index_drawn(IndexState *s, uint64_t model) {
    if (s->first && s->order) __atomic_store_n(&g_order[s->order - 1].of[g_order[s->order - 1].now][s->place - 1].model, model, __ATOMIC_RELAXED);
    s->first = 0;
}
static int bind_in_order(IndexState *s, uint64_t buffer) { // 0: something was changing
    const uint32_t now = __atomic_load_n(&g_order[s->order - 1].now, __ATOMIC_RELAXED), n = __atomic_load_n(&g_order[s->order - 1].n[now ^ 1], __ATOMIC_RELAXED);
    Bound *to = g_order[s->order - 1].of[now], *last = g_order[s->order - 1].of[now ^ 1];
    Indices *x = NULL;
    const uint32_t was = s->next;
    for (uint32_t i = s->next; i < n && i < s->next + NEARBY; i++) {
        if (__atomic_load_n(&last[i].buffer, __ATOMIC_RELAXED) != buffer) continue;
        x = __atomic_load_n(&last[i].x, __ATOMIC_RELAXED), s->next = i + 1;
        break;
    }
    const uint32_t changes = __atomic_load_n(&g_changes, __ATOMIC_ACQUIRE);
    int right = x && !(changes & 1) && __atomic_load_n(&x->buffer, __ATOMIC_RELAXED) == buffer;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    right = right && __atomic_load_n(&g_changes, __ATOMIC_RELAXED) == changes; // what has a buffer is in the lists
    if (stats_on() && (x || s->next == was)) __atomic_fetch_add(right ? &g_followed : &g_not_followed, 1, __ATOMIC_RELAXED);
    if (!right && !find_without_lock(buffer, &x)) return 0;
    s->of = x;
    if (s->place < BOUND) { // also what isn't in the lists, as too small ones aren't
        __atomic_store_n(&to[s->place].x, x, __ATOMIC_RELAXED), __atomic_store_n(&to[s->place].buffer, buffer, __ATOMIC_RELAXED);
        __atomic_store_n(&g_order[s->order - 1].n[now], ++s->place, __ATOMIC_RELAXED), s->first = x != NULL;
    }
    if (s->next + 1 < n) { // the next one was fetched with the bind before
        const Bound *then = last + s->next + 1;
        const Indices *it = __atomic_load_n(&then->x, __ATOMIC_RELAXED);
        if (it) __builtin_prefetch(it), __builtin_prefetch((const char *)it + 64), bg3_depth_fetch(__atomic_load_n(&then->model, __ATOMIC_RELAXED));
        else __builtin_prefetch(&g_bucket[hash_of(__atomic_load_n(&then->buffer, __ATOMIC_RELAXED)) % BUCKETS]);
    }
    return 1;
}
void bg3_vk_index_bind(IndexState *s, VkBuffer b, VkDeviceSize at, VkIndexType type) {
    s->first = 0, s->binds++;
    s->ours = 0, s->of = NULL, s->bytes = type == VK_INDEX_TYPE_UINT32 ? 4 : type == VK_INDEX_TYPE_UINT16 ? 2 : 0;
    if (!at && s->bytes && s->order && __atomic_load_n(&g_quick, __ATOMIC_RELAXED) && bind_in_order(s, (uint64_t)b)) return;
    if (at || !s->bytes || (__atomic_load_n(&g_quick, __ATOMIC_RELAXED) && find_without_lock((uint64_t)b, &s->of))) return;
    pthread_mutex_lock(&g_lock);
    s->of = find((uint64_t)b);
    pthread_mutex_unlock(&g_lock);
}
void bg3_vk_index_vertices(IndexState *s, uint32_t first, uint32_t count, const VkBuffer *b, const VkDeviceSize *at) {
    for (uint32_t i = 0; i < count && first + i < 8; i++) s->vertices[first + i].buffer = (uint64_t)b[i], s->vertices[first + i].at = at[i];
}
// How much larger an instance is than its model. The game has written the matrix by the time of the draw.
static float scale_of(const IndexState *s, uint32_t first_instance) { // with the lock
    const uint64_t about = s->pipeline;
    const Indices *b = find(s->vertices[instance_binding_of(about)].buffer);
    const uint8_t *start = b ? start_of(b->memory) : NULL;
    const uint64_t at = s->vertices[instance_binding_of(about)].at + (uint64_t)first_instance * instance_stride_of(about);
    if (!start || at + 48 > b->size) return 0;
    float row[3][4], most = 0;
    memcpy(row, start + b->at + at, sizeof row);
    for (int k = 0; k < 3; k++) {
        const float l = sqrtf(row[0][k] * row[0][k] + row[1][k] * row[1][k] + row[2][k] * row[2][k]);
        if (!(l > .001f && l < 1000)) return 0;
        if (l > most) most = l;
    }
    return most;
}
static int same_vertices(const IndexState *s, const struct Shadow *h, int32_t vertex) {
    const uint32_t b = binding_of(s->pipeline);
    return h->buffer == s->vertices[b].buffer && h->at == s->vertices[b].at && h->vertex == vertex && ((h->about ^ s->pipeline) & 0xffff00) == 0 &&
           (!(s->pipeline & TEXTURE) || ((h->about ^ s->pipeline) & ALL_OF_IT) == 0); // one that keeps a texture is good for all
}
static void want_shadow(IndexState *s, Indices *x, uint32_t instances, int32_t vertex, uint32_t first_instance) {
    struct Shadow *h = &x->shadow;
    pthread_mutex_lock(&g_lock);
    const float scale = scale_of(s, first_instance);
    if (h->state == NEW && scale > 0 && vertex >= 0) {
        const uint32_t b = binding_of(s->pipeline);
        Indices *v = find(s->vertices[b].buffer);
        if (v) {
            h->buffer = v->buffer, h->at = s->vertices[b].at, h->serial = v->serial, h->vertex = vertex, h->about = s->pipeline;
            h->next = v->users, v->users = x, h->state = WANTED;
        } else x->why = UNREAD, h->state = LEAVE;
    }
    if (h->state == WANTED && same_vertices(s, h, vertex)) {
        if (scale > h->scale) h->scale = scale;
        h->drawn += instances;
    }
    pthread_mutex_unlock(&g_lock);
}
// What makes a thing in the picture the same one as in the last frame: its model, how it is turned, and how large it is; `place` is where
// it stands. 0: that isn't known.
// Where the processor finds the bytes of a buffer, and how many there are; NULL if it can't. This is asked for several hundred draws per frame, by several
// threads. Going through the list of all memory for it, with the lock, took 4 us each (log 177), so the answer is kept with
// the buffer, and read without the lock in the way of find_without_lock.
static const uint8_t *bytes_of(uint64_t buffer, uint64_t *size) {
    const uint32_t before = __atomic_load_n(&g_changes, __ATOMIC_ACQUIRE);
    Indices *b = NULL;
    if (!(before & 1) && find_without_lock(buffer, &b)) {
        if (!b) return NULL;
        const uint32_t known = __atomic_load_n(&b->start_known, __ATOMIC_ACQUIRE);
        const uint8_t *start = __atomic_load_n(&b->start, __ATOMIC_RELAXED);
        const uint64_t at = __atomic_load_n(&b->at, __ATOMIC_RELAXED);
        *size = __atomic_load_n(&b->size, __ATOMIC_RELAXED);
        const int right = known == __atomic_load_n(&g_mappings, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (right && __atomic_load_n(&g_changes, __ATOMIC_RELAXED) == before) return start ? start + at : NULL;
    }
    const uint8_t *start = NULL;
    pthread_mutex_lock(&g_lock);
    if ((b = find(buffer))) {
        if (b->start_known != g_mappings) {
            __atomic_store_n(&b->start, start_of(b->memory), __ATOMIC_RELAXED);
            __atomic_store_n(&b->start_known, g_mappings, __ATOMIC_RELEASE);
        }
        start = b->start ? b->start + b->at : NULL, *size = b->size;
    }
    pthread_mutex_unlock(&g_lock);
    return start;
}
const uint8_t *bg3_vk_index_bytes(uint64_t buffer, uint64_t *size) { return bytes_of(buffer, size); }
int bg3_vk_index_known(uint64_t buffer) {
    pthread_mutex_lock(&g_lock);
    const int known = find(buffer) != NULL;
    pthread_mutex_unlock(&g_lock);
    return known;
}
uint64_t bg3_vk_index_model(const IndexState *s, uint32_t first, int32_t vertex) {
    return s->of ? ((uint64_t)s->of->serial << 32 | first) ^ (uint64_t)(uint32_t)vertex * 0x9e3779b97f4a7c15ull : 0;
}
uint64_t bg3_vk_index_which(const IndexState *s, uint32_t first, int32_t vertex, uint32_t instances, uint32_t first_instance, Placement *to, uint32_t room) {
    if (!s->of || !instances || !(s->pipeline & PLACED)) return 0;
    const uint32_t binding = place_binding_of(s->pipeline), stride = place_stride_of(s->pipeline), n = instances < room ? instances : room;
    uint64_t size = 0;
    const uint8_t *start = bytes_of(s->vertices[binding].buffer, &size);
    const uint64_t at = s->vertices[binding].at + (uint64_t)first_instance * stride;
    if (!start || at + (uint64_t)(n - 1) * stride + sizeof *to > size) return 0;
    for (uint32_t i = 0; i < n; i++) memcpy(to + i, start + at + (uint64_t)i * stride, sizeof *to);
    uint64_t h = (uint64_t)(uintptr_t)s->of ^ (uint64_t)first << 40 ^ (uint64_t)(uint32_t)vertex << 8 ^ instances;
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++) {
            uint32_t w;
            memcpy(&w, &to->row[i][k], 4);
            h = (h ^ w) * 0x9e3779b97f4a7c15ull, h ^= h >> 29;
        }
    return h ? h : 1;
}
// With a count of 0: the game's own indices, for draws that aren't seen here.
uint32_t bg3_vk_index_draw(IndexState *s, VkCommandBuffer cb, uint32_t count, uint32_t instances, uint32_t first, int32_t vertex, uint32_t first_instance) {
    Indices *x = s->of;
    if (count && !s->shadow && stats_on()) {
        const int placed = (s->pipeline & PLACED) != 0;
        __atomic_fetch_add(&g_others[placed][0], (uint64_t)count * instances, __ATOMIC_RELAXED), __atomic_fetch_add(&g_others[placed][1], 1, __ATOMIC_RELAXED);
    }
    if (count && s->shadow && !x && stats_on()) stat(s->shadow, count < SMALLEST ? SMALL : NOT_KNOWN, (uint64_t)count * instances, 0);
    if (!x) return count;
    enum { THEIRS, ORDERED, SHADOW };
    int want = THEIRS;
    if (s->pipeline & ANY_ORDER && !first && count >= SMALLEST) {
        const int state = __atomic_load_n(&x->state, __ATOMIC_ACQUIRE);
        if (state == READY) want = count == x->count && s->bytes == x->bytes ? ORDERED : THEIRS;
        else if (state == NEW) {
            uint32_t none = 0;
            if ((uint64_t)count * s->bytes <= x->size && __atomic_compare_exchange_n(&x->count, &none, count, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
                x->bytes = s->bytes;
                __atomic_store_n(&x->first_frame, __atomic_load_n(&g_frame, __ATOMIC_RELAXED) + 1, __ATOMIC_RELEASE);
            }
            __atomic_fetch_add(&x->drawn, (uint64_t)count * instances, __ATOMIC_RELAXED);
        }
        if (s->shadow && s->pipeline & POSITIONS && count == x->count && s->bytes == x->bytes && shadow_error() > 0) {
            const int shadow = __atomic_load_n(&x->shadow.state, __ATOMIC_ACQUIRE);
            if (shadow == READY) want = same_vertices(s, &x->shadow, vertex) && !(s->pipeline & TEXTURE && __atomic_load_n(&g_no_holes, __ATOMIC_RELAXED)) ? SHADOW : want;
            else if (shadow == NEW || shadow == WANTED) want_shadow(s, x, instances, vertex, first_instance);
        }
    }
    if (count && s->shadow && stats_on()) {
        const int state = __atomic_load_n(&x->shadow.state, __ATOMIC_ACQUIRE);
        const int why = want == SHADOW ? SIMPLER : count < SMALLEST ? SMALL : !(s->pipeline & POSITIONS) ? HOLES : first || count != x->count ? OTHER_PART : state == LEAVE ? x->why : state == READY ? OTHER_VERTICES : WAITS;
        if (why == HOLES) __atomic_fetch_add(&g_kind[s->pipeline >> 8 & (KINDS - 1)], (uint64_t)count * instances, __ATOMIC_RELAXED);
        stat(s->shadow, why, (uint64_t)(want == SHADOW ? x->shadow.count : count) * instances, want == SHADOW ? (uint64_t)(count - x->shadow.count) * instances : 0);
    }
    if (want != s->ours) {
        s->ours = (uint8_t)want;
        const int block = want == SHADOW ? x->shadow.block : x->block;
        g_bind(cb, want ? g_block[block].buffer : (VkBuffer)x->buffer, want == SHADOW ? x->shadow.place : want ? x->place : 0,
               s->bytes == 4 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
    }
    return want == SHADOW ? x->shadow.count : count;
}

// ---- The thread
// The game can destroy a buffer at any time, and its entry may then stand for another one. So the thread asks once for what it
// needs to know, and compares the serial number whenever it takes the lock.
typedef struct { Indices *x; uint32_t serial, count; int bytes; } Job;
static int job_of(Indices *x, uint32_t serial, Job *j) {
    pthread_mutex_lock(&g_lock);
    *j = (Job){x, serial, x->count, x->bytes};
    const int ok = x->serial == serial && x->count && (uint64_t)x->count * x->bytes <= x->size;
    pthread_mutex_unlock(&g_lock);
    return ok;
}
// Copies what the game wrote, in pieces, so that nobody waits long for the lock. Returns 0 if it is gone or can't be read.
static int read_game(const Job *j, uint8_t *to, uint64_t *hash) {
    const Indices *x = j->x;
    const uint32_t size = j->count * (uint32_t)j->bytes, serial = j->serial;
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
static float half(uint16_t h) {
    const int e = h >> 10 & 31;
    const float m = (float)(h & 1023), v = e == 31 ? NAN : e ? ldexpf(m + 1024, e - 25) : ldexpf(m, -24);
    return h & 0x8000 ? -v : v;
}
// The positions of the vertices low to high, in the same way, and if `look` isn't NULL also their texture coordinates and the first
// two parts of the color, which the shaders blend with (shadow_model.h).
static int read_positions(const Indices *x, uint32_t serial, uint32_t low, uint32_t high, float *to, float (*look)[4], uint64_t *hash) {
    const struct Shadow *h = &x->shadow;
    const uint32_t stride = stride_of(h->about), step = PIECE / stride;
    uint64_t sum = 1469598103934665603ull;
    for (uint32_t v = low; v <= high;) {
        const uint32_t n = high - v + 1 < step ? high - v + 1 : step;
        pthread_mutex_lock(&g_lock);
        const Indices *b = x->serial == serial && h->serial ? find(h->buffer) : NULL;
        const uint64_t at = h->at + offset_of(h->about) + ((uint64_t)v + (uint32_t)h->vertex) * stride;
        const uint64_t row = h->at + ((uint64_t)v + (uint32_t)h->vertex) * stride;
        const uint8_t *start = b && b->serial == h->serial && at + (uint64_t)(n - 1) * stride + 12 <= b->size && (!look || row + (uint64_t)n * stride <= b->size) ? start_of(b->memory) : NULL;
        for (uint32_t i = 0; start && look && i < n; i++) {
            const uint8_t *from = start + b->at + row + (size_t)i * stride;
            float *l = look[v - low + i];
            uint16_t uv[2];
            memcpy(uv, from + texture_of(h->about), 4);
            l[0] = half(uv[0]), l[1] = half(uv[1]), l[2] = l[3] = 0;
            if (h->about & COLOR) for (int k = 0; k < 2; k++) l[2 + k] = (float)from[color_of(h->about) + (uint32_t)k] / 255;
        }
        for (uint32_t i = 0; start && i < n; i++) memcpy(to + (size_t)(v - low + i) * 3, start + b->at + at + (size_t)i * stride, 12);
        pthread_mutex_unlock(&g_lock);
        if (!start) return 0;
        for (uint32_t i = 0; i < n * 3; i++) {
            uint32_t w;
            memcpy(&w, to + (size_t)(v - low) * 3 + i, 4);
            sum = (sum ^ w) * 1099511628211ull, sum ^= sum >> 29;
        }
        for (uint32_t i = 0; look && i < n * 4; i++) {
            uint32_t w;
            memcpy(&w, &look[v - low][i], 4);
            sum = (sum ^ w) * 1099511628211ull, sum ^= sum >> 29;
        }
        v += n;
    }
    *hash = sum;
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
static int make_room(uint32_t size, int *block, uint32_t *place) {
    pthread_mutex_lock(&g_lock);
    int room = find_room(size, block, place), b = 0;
    pthread_mutex_unlock(&g_lock);
    while (b < BLOCKS && g_block[b].start) b++;
    if (!room && b < BLOCKS && new_block(b)) {
        pthread_mutex_lock(&g_lock);
        room = find_room(size, block, place);
        pthread_mutex_unlock(&g_lock);
    }
    return room;
}
static void leave(Indices *x, uint32_t serial, int *state) {
    pthread_mutex_lock(&g_lock);
    if (x->serial == serial) __atomic_store_n(state, LEAVE, __ATOMIC_RELEASE); // its copy stays until the buffer goes: it may be in use
    pthread_mutex_unlock(&g_lock);
}
enum { ORDER = 1, SHADOW = 2, TEXTURED = 3 };
static OrderKey key_of(const Job *j, int what, uint64_t hash, uint64_t vertices, float error) {
    uint32_t bits;
    memcpy(&bits, &error, 4);
    return (OrderKey){hash ^ (vertices * 0x9e3779b97f4a7c15ull + bits) * (what != ORDER), (uint64_t)what << 40 | (uint64_t)j->bytes << 32 | j->count};
}
static int order_of(const Job *j, const uint8_t *in, uint8_t *out, uint64_t hash, uint32_t *before, uint32_t *after) {
    const OrderKey key = key_of(j, ORDER, hash, 0, 0);
    uint32_t size = j->count * (uint32_t)j->bytes;
    const int known = bg3_order_cache_get(key, out, size, &size, before, after);
    if (known) return known == ORDER_CACHE_FOUND;
    const int better = bg3_index_order(in, out, j->count, j->bytes, before, after);
    if (*before) bg3_order_cache_put(key, out, better ? size : 0, *before, *after); // else it couldn't be worked out
    return better;
}
static void sort_one(Indices *x, uint32_t serial, uint8_t *in, uint8_t *out) {
    uint64_t hash;
    uint32_t before, after;
    Job j;
    if (!job_of(x, serial, &j) || !read_game(&j, in, &hash) || !order_of(&j, in, out, hash, &before, &after)) {
        leave(x, serial, &x->state);
        return;
    }
    int block = -1;
    uint32_t place = 0;
    const uint32_t size = j.count * (uint32_t)j.bytes;
    const int room = make_room(size, &block, &place);
    if (room) memcpy(g_block[block].start + place, out, size);
    pthread_mutex_lock(&g_lock);
    if (room && x->serial == serial) {
        x->block = block, x->place = place, x->hash = hash, x->before = before, x->after = after;
        x->sorted_frame = __atomic_load_n(&g_frame, __ATOMIC_RELAXED);
        __atomic_store_n(&x->state, SORTED, __ATOMIC_RELEASE);
    } else if (room) give_back(block, place, size);
    pthread_mutex_unlock(&g_lock);
    if (!room) leave(x, serial, &x->state);
}
static uint32_t index_at(const uint8_t *in, uint32_t i, int bytes) { return bytes == 4 ? ((const uint32_t *)(const void *)in)[i] : ((const uint16_t *)(const void *)in)[i]; }
static void range_of(const uint8_t *in, uint32_t count, int bytes, uint32_t *low, uint32_t *high) {
    *low = UINT32_MAX, *high = 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t v = index_at(in, i, bytes);
        if (v < *low) *low = v;
        if (v > *high) *high = v;
    }
}
// Makes the shadow model in `out`. Returns how many indices it has; 0 if it isn't worth it.
static uint32_t shadow_of(const Job *j, uint8_t *in, uint8_t *out, uint64_t *indices, uint64_t *hash, uint32_t *before, uint32_t *after) {
    Indices *x = j->x;
    const uint32_t count = j->count;
    uint32_t low, high, n = 0;
    if (!read_game(j, in, indices)) return 0;
    pthread_mutex_lock(&g_lock);
    const float scale = x->serial == j->serial ? x->shadow.scale : 0;
    pthread_mutex_unlock(&g_lock);
    if (!(scale > 0)) return 0;
    range_of(in, count, j->bytes, &low, &high);
    if (high - low >= count * 4) return 0;
    const uint32_t vertices = high - low + 1;
    float *position = malloc((size_t)vertices * 12), least[3] = {INFINITY, INFINITY, INFINITY}, most[3] = {-INFINITY, -INFINITY, -INFINITY};
    float (*look)[4] = x->shadow.about & TEXTURE ? malloc((size_t)vertices * sizeof *look) : NULL;
    const int textured = look != NULL, enough = textured || !(x->shadow.about & TEXTURE);
    uint32_t *index = malloc((size_t)count * 4);
    ShadowModel *m = NULL;
    const float error = shadow_error() / scale;
    const int read = position && index && enough && read_positions(x, j->serial, low, high, position, look, hash);
    OrderKey key = {0};
    if (read) {
        key = key_of(j, textured ? TEXTURED : SHADOW, *indices, *hash, error);
        uint32_t size;
        const int known = bg3_order_cache_get(key, out, count * (uint32_t)j->bytes, &size, before, after);
        if (known) {
            free(position), free(look), free(index);
            return known == ORDER_CACHE_FOUND ? size / (uint32_t)j->bytes : 0;
        }
        for (uint32_t i = 0; i < count; i++) {
            index[i] = index_at(in, i, j->bytes) - low;
            for (int k = 0; k < 3; k++) least[k] = fminf(least[k], position[index[i] * 3 + k]), most[k] = fmaxf(most[k], position[index[i] * 3 + k]);
        }
        *before = bg3_index_runs(index, count, vertices);
        m = bg3_shadow_model(position, (const float *)look, vertices, index, count);
    }
    free(position), free(look);
    if (m) {
        // Small things keep their shape: no more than a hundredth of their size.
        const float size = sqrtf((most[0] - least[0]) * (most[0] - least[0]) + (most[1] - least[1]) * (most[1] - least[1]) + (most[2] - least[2]) * (most[2] - least[2]));
        n = bg3_shadow_model_to(m, fminf(error, size / 100));
        uint32_t was;
        if (n) {
            if (!bg3_index_order(bg3_shadow_model_index(m), index, n, 4, &was, after)) memcpy(index, bg3_shadow_model_index(m), (size_t)n * 4);
            *after = bg3_index_runs(index, n, vertices);
        }
        if (!n || *after > *before - *before / 8) n = 0;
        for (uint32_t i = 0; i < n; i++) {
            if (j->bytes == 4) ((uint32_t *)(void *)out)[i] = index[i] + low;
            else ((uint16_t *)(void *)out)[i] = (uint16_t)(index[i] + low);
        }
        bg3_shadow_model_free(m);
        bg3_order_cache_put(key, out, n * (uint32_t)j->bytes, *before, *after);
    }
    free(index);
    return n;
}
static void shadow_one(Indices *x, uint32_t serial, uint8_t *in, uint8_t *out) {
    uint64_t indices = 0, hash = 0;
    uint32_t before = 0, after = 0, place = 0;
    Job j;
    const uint32_t n = !job_of(x, serial, &j) ? 0 : shadow_of(&j, in, out, &indices, &hash, &before, &after);
    int block = -1;
    const int room = n && make_room(n * (uint32_t)j.bytes, &block, &place);
    if (room) memcpy(g_block[block].start + place, out, (size_t)n * (uint32_t)j.bytes);
    pthread_mutex_lock(&g_lock);
    struct Shadow *h = &x->shadow;
    if (room && x->serial == serial && h->state == WANTED) {
        h->block = block, h->place = place, h->count = n, h->indices = indices, h->hash = hash, h->before = before, h->after = after;
        h->sorted_frame = __atomic_load_n(&g_frame, __ATOMIC_RELAXED);
        __atomic_store_n(&h->state, SORTED, __ATOMIC_RELEASE);
    } else {
        if (room) give_back(block, place, n * (uint32_t)j.bytes);
        if (x->serial == serial) x->why = n ? NO_ROOM : hash ? NO_GAIN : UNREAD, __atomic_store_n(&h->state, LEAVE, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&g_lock);
}
// Whether the vertices and the indices are still what it was made of. Returns 1 if they have changed.
static int check_shadow(Indices *x, uint32_t serial, uint8_t *in) {
    struct Shadow *h = &x->shadow;
    uint64_t indices = 0, hash = 0;
    uint32_t low, high;
    Job j;
    int ok = job_of(x, serial, &j) && read_game(&j, in, &indices) && indices == h->indices;
    if (ok) {
        range_of(in, j.count, j.bytes, &low, &high);
        float *position = high - low < j.count * 4 ? malloc(((size_t)high - low + 1) * 12) : NULL;
        float (*look)[4] = position && x->shadow.about & TEXTURE ? malloc(((size_t)high - low + 1) * sizeof *look) : NULL;
        ok = position && (look || !(x->shadow.about & TEXTURE)) && read_positions(x, serial, low, high, position, look, &hash);
        free(position), free(look);
    }
    pthread_mutex_lock(&g_lock);
    const int here = x->serial == serial && (h->state == SORTED || h->state == READY), same = ok && hash == h->hash;
    if (here && !same) {
        x->why = CHANGED;
        static int told;
        if (stats_on() && told < 40) told++, fprintf(stderr, "[index] a shadow model of %u indices, %u frames old: %s\n", x->count, __atomic_load_n(&g_frame, __ATOMIC_RELAXED) - h->sorted_frame,
                                                     !j.count || !hash ? "can't be read" : indices != h->indices ? "other indices" : "other positions");
    }
    if (here) __atomic_store_n(&h->state, same ? READY : LEAVE, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_lock);
    return here && !same;
}
// How often one that is in use is read again. None has changed in more than 200 logs of the console since log 44, and each time costs a look at all its vertices.
static const uint64_t AGAIN_NS = 500000000;
// What one look at all of them finds to do: the AT_ONCE heaviest of a kind. A look costs more than what is known from the file, so each is good for several.
enum { AT_ONCE = 8 };
typedef struct { Indices *x; uint32_t serial; uint64_t weight; } Next;
typedef struct { Next at[AT_ONCE]; int n; } Few;
static void keep(Few *f, Indices *x, uint64_t weight) { // heaviest first
    int i = f->n < AT_ONCE ? f->n++ : AT_ONCE - 1;
    if (i == AT_ONCE - 1 && f->at[i].x && f->at[i].weight >= weight) return;
    for (; i && f->at[i - 1].weight < weight; i--) f->at[i] = f->at[i - 1];
    f->at[i] = (Next){x, x->serial, weight};
}
static void check_order(Indices *x, uint32_t serial, uint8_t *in, uint32_t *changed) {
    uint64_t hash;
    Job j;
    if (!job_of(x, serial, &j) || !read_game(&j, in, &hash)) {
        leave(x, serial, &x->state);
        return;
    }
    pthread_mutex_lock(&g_lock);
    if (x->serial == serial) {
        *changed += hash != x->hash;
        __atomic_store_n(&x->state, hash == x->hash ? READY : LEAVE, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&g_lock);
}
static void worker(void *unused) {
    (void)unused;
    os_thread_name("model order");
    uint8_t *in = malloc(BLOCK / 2), *out = malloc(BLOCK / 2);
    uint32_t changed = 0, sweep = 0;
    uint64_t busy = 0, told = 0, last_done = 0, last_check = 0, looks = 0;
    enum { LOOK, ORDER, SHADOW, CHECK, AGAIN, KINDS };
    uint64_t part[KINDS] = {0}; // of busy
    while (in && out) {
        // What to do next: new ones by how much they are drawn, those whose copies are waiting, the same for shadows, or a look at an old one.
        Few few[AGAIN] = {0}; // by kind; LOOK: orders to be checked
        Indices *again = NULL;
        const uint32_t frame = __atomic_load_n(&g_frame, __ATOMIC_RELAXED);
        uint32_t again_serial = 0, ready = 0, waiting = 0, left = 0, shadows = 0;
        uint64_t before = 0, after = 0, bytes = 0, shadow_before = 0, shadow_after = 0, now = os_monotonic_ns();
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < BUCKETS; i++) {
            if (i % 64 == 63) pthread_mutex_unlock(&g_lock), pthread_mutex_lock(&g_lock); // the game draws meanwhile
            for (Indices *x = g_bucket[i]; x; x = x->next) {
                const uint32_t first = __atomic_load_n(&x->first_frame, __ATOMIC_ACQUIRE);
                if (x->state == NEW && first && frame > first + 4) {
                    waiting++;
                    keep(&few[ORDER], x, x->drawn);
                }
                if (x->state == SORTED) {
                    waiting++;
                    if (frame > x->sorted_frame + 30) keep(&few[LOOK], x, 0);
                }
                if (x->state == READY) ready++, before += x->before, after += x->after, bytes += (uint64_t)x->count * x->bytes;
                if ((x->state == READY || x->shadow.state == READY) && x->serial > sweep && (!again || x->serial < again_serial)) again = x, again_serial = x->serial;
                left += x->state == LEAVE;
                const struct Shadow *h = &x->shadow;
                if (h->state == WANTED && x->state != NEW) {
                    waiting++;
                    keep(&few[SHADOW], x, h->drawn * x->count);
                }
                if (h->state == SORTED) {
                    waiting++;
                    if (frame > h->sorted_frame + 30) keep(&few[CHECK], x, 0);
                }
                if (h->state == READY) shadows++, shadow_before += h->before, shadow_after += h->after, bytes += (uint64_t)h->count * x->bytes;
            }
        }
        pthread_mutex_unlock(&g_lock);
        const uint64_t looked = os_monotonic_ns();
        looks++;
        busy += looked - now, part[LOOK] += looked - now;
        const uint64_t done = (uint64_t)ready << 40 | (uint64_t)shadows << 20 | left;
        if (done != last_done && now - told > 5000000000ull) {
            fprintf(stderr, "[index] %u models in a better order (%u left as they are, %u waiting, %u changed): %.2f million vertices instead of %.2f to draw each once; %u for shadows, %.2f instead of %.2f; %llu KiB, %llu ms of work; %u of %u were known\n",
                    ready, left, waiting, changed, (double)after / 1e6, (double)before / 1e6, shadows, (double)shadow_after / 1e6, (double)shadow_before / 1e6, (unsigned long long)bytes >> 10, (unsigned long long)(busy / 1000000), bg3_order_cache_known, bg3_order_cache_asked);
            fprintf(stderr, "[index] of the work: looking for the next %llu ms in %llu looks, orders %llu, for shadows %llu, checked before use %llu, looked at again %llu\n", (unsigned long long)(part[LOOK] / 1000000), (unsigned long long)looks,
                    (unsigned long long)(part[ORDER] / 1000000), (unsigned long long)(part[SHADOW] / 1000000), (unsigned long long)(part[CHECK] / 1000000), (unsigned long long)(part[AGAIN] / 1000000));
            told = now, last_done = done;
        }
        static const int order[] = {ORDER, LOOK, SHADOW, CHECK}; // a model's order comes before its shadow
        int did = 0;
        for (int o = 0; o < 4; o++) {
            for (int i = 0; i < few[order[o]].n; i++) {
                Indices *x = few[order[o]].at[i].x;
                const uint32_t serial = few[order[o]].at[i].serial;
                const uint64_t from = os_monotonic_ns();
                if (order[o] == ORDER) sort_one(x, serial, in, out);
                else if (order[o] == LOOK) check_order(x, serial, in, &changed);
                else if (order[o] == SHADOW) shadow_one(x, serial, in, out);
                else changed += (uint32_t)check_shadow(x, serial, in);
                const uint64_t took = os_monotonic_ns() - from;
                busy += took, part[order[o] == LOOK ? CHECK : order[o]] += took, did++;
                os_sleep_ns(took + 200000); // half of the time is for the game
            }
        }
        if (!did && again && now - last_check >= AGAIN_NS) {
            sweep = again_serial, last_check = now;
            if (again->shadow.state == READY) changed += (uint32_t)check_shadow(again, again_serial, in);
            if (again->state == READY) check_order(again, again_serial, in, &changed); // else it only has a shadow model
            const uint64_t took = os_monotonic_ns() - looked;
            busy += took, part[AGAIN] += took;
        } else if (!again) sweep = 0;
        tell_stats();
        if (!did) bg3_order_cache_flush();
        // A look that finds nothing is the usual case, and all of them together took more time than the work (19 of 27 s in log 320, ten a second).
        os_sleep_ns(did ? looked - now + 1000000 : AGAIN_NS);
    }
    free(in), free(out);
}
// ---- Boxes around models
// Worked out on a thread of their own, once for each part of a model that is asked for. What a box was made of isn't looked at again:
// a buffer that goes away takes its serial with it, and the game doesn't change a model that it draws.
// One box around something long and bent is mostly empty: on the Mac a quarter of the things that couldn't be seen had one that could. So there are
// up to 16, each around some of the triangles; the largest is halved until there are enough.
enum { MODELS = 1 << 12, ASKED = 256, BOX_NEW = 0, BOX_ASKED, BOX_READY, BOX_NEVER };
static struct { uint64_t key; int state; ModelBox box; } g_box[MODELS];
typedef struct { uint32_t slot, first, count, serial, vertex_serial, stride; int32_t vertex; int bytes; uint64_t indices, vertices, at, key; } BoxJob;
static BoxJob g_boxes[ASKED];
static uint32_t g_boxes_asked, g_boxes_done, g_boxes_known;
static pthread_mutex_t g_box_lock = PTHREAD_MUTEX_INITIALIZER; // taken inside g_lock or alone, never the other way round
static void box_worker(void *unused);
int bg3_vk_index_box(const IndexState *s, uint32_t first, uint32_t count, int32_t vertex, ModelBox *box) {
    const int shadow = (s->pipeline & POSITIONS) != 0; // one of a shadow map, which says it in its own way
    if (!s->of || !(shadow || s->pipeline & BOXED) || !count) return 0;
    static int started;
    if (!__atomic_exchange_n(&started, 1, __ATOMIC_RELAXED) && os_thread_start(box_worker, NULL, 0x10000)) fprintf(stderr, "[index] no boxes around models\n");
    const uint32_t binding = shadow ? binding_of(s->pipeline) : corner_binding_of(s->pipeline), stride = shadow ? stride_of(s->pipeline) : corner_stride_of(s->pipeline),
                   offset = shadow ? offset_of(s->pipeline) : corner_offset_of(s->pipeline);
    int known = 0;
    pthread_mutex_lock(&g_lock);
    const Indices *v = find(s->vertices[binding].buffer);
    if (v) {
        const BoxJob j = {.first = first, .count = count, .serial = s->of->serial, .vertex_serial = v->serial, .stride = stride, .vertex = vertex, .bytes = s->bytes,
                          .indices = s->of->buffer, .vertices = v->buffer, .at = s->vertices[binding].at + offset};
        uint64_t h = 1469598103934665603ull;
        const uint64_t part[] = {j.first, j.count, j.serial, j.vertex_serial, j.stride, (uint32_t)j.vertex, j.at};
        for (unsigned i = 0; i < sizeof part / sizeof *part; i++) h = (h ^ part[i]) * 0x9e3779b97f4a7c15ull, h ^= h >> 31;
        h |= 1;
        pthread_mutex_lock(&g_box_lock);
        if (g_boxes_known > MODELS * 3 / 4 && g_boxes_done == g_boxes_asked) memset(g_box, 0, sizeof g_box), g_boxes_known = 0; // others by now
        uint32_t i = (uint32_t)(h >> 40) % MODELS;
        while (g_box[i].key && g_box[i].key != h) i = (i + 1) % MODELS;
        if (g_box[i].key && g_box[i].state == BOX_READY) *box = g_box[i].box, known = 1;
        else if (!g_box[i].key && g_boxes_known <= MODELS * 3 / 4 && g_boxes_asked - g_boxes_done < ASKED) {
            g_box[i].key = h, g_box[i].state = BOX_ASKED, g_boxes_known++;
            BoxJob *to = &g_boxes[g_boxes_asked++ % ASKED];
            *to = j, to->slot = i, to->key = h;
        }
        pthread_mutex_unlock(&g_box_lock);
    }
    pthread_mutex_unlock(&g_lock);
    return known;
}
typedef struct { float low[3], high[3]; } Corners;
static void widen(Corners *c, const float *p) {
    for (int k = 0; k < 3; k++) c->low[k] = fminf(c->low[k], p[k]), c->high[k] = fmaxf(c->high[k], p[k]);
}
static const Corners NOWHERE = {{INFINITY, INFINITY, INFINITY}, {-INFINITY, -INFINITY, -INFINITY}};
static Corners around_triangles(const uint32_t *index, uint32_t n, const float (*p)[3]) {
    Corners c = NOWHERE;
    for (uint32_t i = 0; i < n * 3; i++) widen(&c, p[index[i]]);
    return c;
}
// The model's triangles, sorted into parts, and a box around each
static void divide(uint32_t *index, uint32_t triangles, const float (*p)[3], ModelBox *box) {
    struct { uint32_t from, n; Corners c; } part[MODEL_PARTS] = {{0, triangles, around_triangles(index, triangles, p)}};
    const Corners all = part[0].c;
    int parts = 1;
    uint32_t done = 0; // parts that can't be halved
    while (parts < MODEL_PARTS) {
        int best = -1;
        float most = -1;
        for (int i = 0; i < parts; i++) {
            const float x = part[i].c.high[0] - part[i].c.low[0], y = part[i].c.high[1] - part[i].c.low[1], z = part[i].c.high[2] - part[i].c.low[2], area = x * y + y * z + z * x;
            if (!(done >> i & 1) && part[i].n > 1 && area > most) best = i, most = area;
        }
        if (best < 0) break;
        uint32_t *const t = index + (size_t)part[best].from * 3;
        const uint32_t n = part[best].n;
        Corners middles = NOWHERE; // three times those of the triangles
        for (uint32_t i = 0; i < n; i++) {
            float m[3];
            for (int k = 0; k < 3; k++) m[k] = p[t[i * 3]][k] + p[t[i * 3 + 1]][k] + p[t[i * 3 + 2]][k];
            widen(&middles, m);
        }
        int k = 0;
        for (int o = 1; o < 3; o++) if (middles.high[o] - middles.low[o] > middles.high[k] - middles.low[k]) k = o;
        const float half = (middles.low[k] + middles.high[k]) / 2;
        uint32_t left = 0;
        for (uint32_t i = 0; i < n; i++) {
            if (p[t[i * 3]][k] + p[t[i * 3 + 1]][k] + p[t[i * 3 + 2]][k] > half) continue;
            for (int c = 0; c < 3; c++) { const uint32_t x = t[i * 3 + (uint32_t)c]; t[i * 3 + (uint32_t)c] = t[left * 3 + (uint32_t)c], t[left * 3 + (uint32_t)c] = x; }
            left++;
        }
        if (!left || left == n) { done |= 1u << best; continue; }
        part[parts].from = part[best].from + left, part[parts].n = n - left, part[parts].c = around_triangles(t + (size_t)left * 3, n - left, p), parts++;
        part[best].n = left, part[best].c = around_triangles(t, left, p);
    }
    memcpy(box->low, all.low, sizeof box->low), memcpy(box->high, all.high, sizeof box->high), box->parts = (uint8_t)parts;
    for (int i = 0; i < parts; i++)
        for (int k = 0; k < 3; k++) {
            const float size = all.high[k] - all.low[k], to = size > 0 ? 255 / size : 0;
            const float low = floorf((part[i].c.low[k] - all.low[k]) * to), high = ceilf((part[i].c.high[k] - all.low[k]) * to);
            box->part[i][k] = (uint8_t)(low < 0 ? 0 : low > 255 ? 255 : low), box->part[i][3 + k] = (uint8_t)(high < 0 ? 0 : high > 255 ? 255 : high);
        }
}
static int box_of(const BoxJob *j, ModelBox *box) { // reads a piece at a time, as the game's threads want the lock, too
    enum { MOST = 1 << 21 };
    const uint32_t count = j->count / 3 * 3;
    if (!count || count > MOST) return 0;
    uint32_t *index = malloc((size_t)count * 4), low = UINT32_MAX, high = 0;
    float(*p)[3] = NULL;
    int ok = 0;
    for (uint32_t at = 0; index && at < count;) {
        const uint32_t n = count - at < 2048 ? count - at : 2048;
        const uint64_t from = ((uint64_t)j->first + at) * (uint32_t)j->bytes;
        uint16_t small[2048];
        pthread_mutex_lock(&g_lock);
        const Indices *x = find(j->indices);
        const uint8_t *start = x && x->serial == j->serial && from + (uint64_t)n * (uint32_t)j->bytes <= x->size ? start_of(x->memory) : NULL;
        if (start) memcpy(j->bytes == 4 ? (void *)(index + at) : (void *)small, start + x->at + from, n * (uint32_t)j->bytes);
        pthread_mutex_unlock(&g_lock);
        if (!start) goto out;
        for (uint32_t i = 0; i < n; i++) {
            if (j->bytes != 4) index[at + i] = small[i];
            const uint32_t v = index[at + i];
            low = v < low ? v : low, high = v > high ? v : high;
        }
        at += n;
    }
    if (!index || high < low || high - low >= MOST || (int64_t)low + j->vertex < 0) goto out;
    const uint32_t vertices = high - low + 1;
    if (!(p = malloc((size_t)vertices * sizeof *p))) goto out;
    for (uint32_t v = 0; v < vertices;) {
        const uint32_t n = vertices - v < 256 ? vertices - v : 256;
        const uint64_t from = j->at + ((uint64_t)((int64_t)low + j->vertex) + v) * j->stride;
        pthread_mutex_lock(&g_lock);
        const Indices *b = find(j->vertices);
        const uint8_t *start = b && b->serial == j->vertex_serial && from + (uint64_t)(n - 1) * j->stride + 12 <= b->size ? start_of(b->memory) : NULL;
        for (uint32_t i = 0; start && i < n; i++) memcpy(p[v + i], start + b->at + from + (uint64_t)i * j->stride, 12);
        pthread_mutex_unlock(&g_lock);
        if (!start) goto out;
        for (uint32_t i = 0; i < n; i++)
            for (int k = 0; k < 3; k++) if (!isfinite(p[v + i][k])) goto out;
        v += n;
    }
    for (uint32_t i = 0; i < count; i++) index[i] -= low;
    divide(index, count / 3, (const float(*)[3])p, box), ok = 1;
out:
    free(index), free(p);
    return ok;
}
static void box_worker(void *unused) {
    (void)unused;
    os_thread_name("model boxes");
    for (;;) {
        pthread_mutex_lock(&g_box_lock);
        const int any = g_boxes_done != g_boxes_asked;
        const BoxJob j = g_boxes[g_boxes_done % ASKED];
        pthread_mutex_unlock(&g_box_lock);
        if (!any) { os_sleep_ns(10000000); continue; }
        ModelBox box;
        const uint64_t before = os_monotonic_ns();
        const int ok = box_of(&j, &box);
        pthread_mutex_lock(&g_box_lock);
        if (g_box[j.slot].key == j.key) {
            if (ok) g_box[j.slot].box = box;
            g_box[j.slot].state = ok ? BOX_READY : BOX_NEVER;
        }
        g_boxes_done++;
        pthread_mutex_unlock(&g_box_lock);
        os_sleep_ns(os_monotonic_ns() - before + 100000); // half of the time is for the game
    }
}
void bg3_vk_index_device(PFN_vkGetInstanceProcAddr gipa, PFN_vkGetDeviceProcAddr gdpa, VkInstance instance, VkPhysicalDevice gpu, VkDevice dev) {
    if (!bg3_vk_index_on() || g_dev) return;
    g_dev = dev, g_gdpa = gdpa;
    g_bind = (PFN_vkCmdBindIndexBuffer)gdpa(dev, "vkCmdBindIndexBuffer");
    PFN_vkGetPhysicalDeviceMemoryProperties get = (PFN_vkGetPhysicalDeviceMemoryProperties)gipa(instance, "vkGetPhysicalDeviceMemoryProperties");
    if (get) get(gpu, &g_types);
    if (!g_bind || !get || os_thread_start(worker, NULL, 0x10000)) fprintf(stderr, "[index] models stay as they are\n");
}
void bg3_vk_index_frame(void) {
    __atomic_fetch_add(&g_frame, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&g_no_holes, bg3_ab_off("holes"), __ATOMIC_RELAXED);
    static int quick = -1;
    if (quick < 0) {
        const char *e = getenv("BG3_QUICK_BIND");
        quick = e && atoi(e);
        if (quick) fprintf(stderr, "[index] index buffers are looked up without a lock\n");
    }
    __atomic_store_n(&g_quick, quick && !bg3_ab_off("bind"), __ATOMIC_RELAXED);
    static int ahead = -1;
    if (ahead < 0) { const char *e = getenv("BG3_BIND_AHEAD"); ahead = e && atoi(e) > 0; }
    __atomic_store_n(&g_ahead, ahead && !bg3_ab_off("ahead"), __ATOMIC_RELAXED);
    tell_pass_time();
}
