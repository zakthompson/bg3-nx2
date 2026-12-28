// The game takes graphics memory in blocks of up to 256 MiB and puts its buffers and images into them; on the console every block
// is real memory from the start. BG3_VK_ROOM=<frames>: every so many frames the log says how much of the blocks has something in
// it, and lists the largest images. Costs a lock per object made; only for looking.
#include "vk_room.h"
#include "../../platform/os/os.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t object, memory, size; uint32_t w, h, d; uint16_t mips, layers; int format, image; uint32_t usage; } Object;
typedef struct { uint64_t memory, size, bound; uint32_t type, objects; } Block;
enum { OBJECTS = 1 << 17, BLOCKS = 1 << 15, SHOWN = 24, BIG = 16 << 20 };
static Object *g_object; // open addressing by handle; `object` 1: was used
static Block *g_block;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static PFN_vkGetBufferMemoryRequirements g_ask_buffer;
static PFN_vkGetImageMemoryRequirements g_ask_image;
static PFN_vkAllocateMemory g_alloc;
static PFN_vkFreeMemory g_free;
static PFN_vkCreateImage g_image;
static PFN_vkCreateBuffer g_buffer;
static PFN_vkBindBufferMemory g_bind_buffer;
static PFN_vkBindImageMemory g_bind_image;
static PFN_vkBindBufferMemory2 g_bind_buffer2;
static PFN_vkBindImageMemory2 g_bind_image2;
static PFN_vkDestroyBuffer g_destroy_buffer;
static PFN_vkDestroyImage g_destroy_image;

static uint32_t every(void) {
    static int v = -1;
    if (v < 0) {
        v = getenv("BG3_VK_ROOM") ? atoi(getenv("BG3_VK_ROOM")) : 0;
        if (v > 0) g_object = calloc(OBJECTS, sizeof *g_object), g_block = calloc(BLOCKS, sizeof *g_block);
        if (v < 0 || !g_object || !g_block) v = 0;
    }
    return (uint32_t)v;
}
static uint32_t hash(uint64_t h) { return (uint32_t)((h >> 4) * 0x9e3779b97f4a7c15ull >> 40); }
static Object *object(uint64_t h, int make) {
    Object *gone = NULL;
    for (uint32_t i = hash(h) % OBJECTS, n = 0; n < OBJECTS; i = (i + 1) % OBJECTS, n++) {
        Object *o = &g_object[i];
        if (o->object == h) return o;
        if (o->object == 1 && !gone) gone = o;
        if (!o->object) {
            if (!make) return NULL;
            o = gone ? gone : o;
            memset(o, 0, sizeof *o), o->object = h;
            return o;
        }
    }
    return NULL;
}
static Block *block(uint64_t h, int make) {
    for (uint32_t i = 0, k = hash(h) % BLOCKS; i < BLOCKS; i++, k = (k + 1) % BLOCKS) {
        if (g_block[k].memory == h) return &g_block[k];
        if (!g_block[k].memory && make) return g_block[k].memory = h, &g_block[k];
        if (!g_block[k].memory) return NULL;
    }
    return NULL;
}
static void bound(uint64_t h, VkDeviceMemory memory, VkDeviceSize size, int image) {
    pthread_mutex_lock(&g_lock);
    Object *o = object(h, 1);
    Block *b = block((uint64_t)memory, 0);
    if (o && b) o->memory = (uint64_t)memory, o->size = size, o->image = image, b->bound += size, b->objects++;
    pthread_mutex_unlock(&g_lock);
}
static void gone(uint64_t h) {
    if (!h) return;
    pthread_mutex_lock(&g_lock);
    Object *o = object(h, 0);
    if (o) {
        Block *b = o->memory ? block(o->memory, 0) : NULL;
        if (b && b->size) b->bound -= o->size, b->objects--;
        o->object = 1;
    }
    pthread_mutex_unlock(&g_lock);
}
static void bound_buffer(VkDevice dev, VkBuffer b, VkDeviceMemory m) {
    VkMemoryRequirements r;
    g_ask_buffer(dev, b, &r), bound((uint64_t)b, m, r.size, 0);
}
static void bound_image(VkDevice dev, VkImage i, VkDeviceMemory m) {
    VkMemoryRequirements r;
    if (i && m) g_ask_image(dev, i, &r), bound((uint64_t)i, m, r.size, 1);
}
static VkResult VKAPI_CALL room_alloc(VkDevice dev, const VkMemoryAllocateInfo *in, const VkAllocationCallbacks *a, VkDeviceMemory *out) {
    const VkResult r = g_alloc(dev, in, a, out);
    if (r != VK_SUCCESS) return r;
    pthread_mutex_lock(&g_lock);
    Block *b = block((uint64_t)*out, 1);
    if (b) b->size = in->allocationSize, b->type = in->memoryTypeIndex, b->bound = 0, b->objects = 0;
    pthread_mutex_unlock(&g_lock);
    return r;
}
static void VKAPI_CALL room_free(VkDevice dev, VkDeviceMemory m, const VkAllocationCallbacks *a) {
    pthread_mutex_lock(&g_lock);
    Block *b = m ? block((uint64_t)m, 0) : NULL;
    if (b) b->size = b->bound = 0, b->objects = 0; // the place is kept, so that others behind it are found
    pthread_mutex_unlock(&g_lock);
    g_free(dev, m, a);
}
static VkResult VKAPI_CALL room_image(VkDevice dev, const VkImageCreateInfo *in, const VkAllocationCallbacks *a, VkImage *out) {
    const VkResult r = g_image(dev, in, a, out);
    if (r != VK_SUCCESS) return r;
    pthread_mutex_lock(&g_lock);
    Object *o = object((uint64_t)*out, 1);
    if (o) o->w = in->extent.width, o->h = in->extent.height, o->d = in->extent.depth, o->mips = (uint16_t)in->mipLevels, o->layers = (uint16_t)in->arrayLayers, o->format = in->format, o->usage = in->usage;
    pthread_mutex_unlock(&g_lock);
    return r;
}
static VkResult VKAPI_CALL room_buffer(VkDevice dev, const VkBufferCreateInfo *in, const VkAllocationCallbacks *a, VkBuffer *out) {
    const VkResult r = g_buffer(dev, in, a, out);
    if (r != VK_SUCCESS) return r;
    pthread_mutex_lock(&g_lock);
    Object *o = object((uint64_t)*out, 1);
    if (o) o->usage = in->usage;
    pthread_mutex_unlock(&g_lock);
    return r;
}
static VkResult VKAPI_CALL room_bind_buffer(VkDevice dev, VkBuffer b, VkDeviceMemory m, VkDeviceSize at) {
    const VkResult r = g_bind_buffer(dev, b, m, at);
    if (r == VK_SUCCESS) bound_buffer(dev, b, m);
    return r;
}
static VkResult VKAPI_CALL room_bind_image(VkDevice dev, VkImage i, VkDeviceMemory m, VkDeviceSize at) {
    const VkResult r = g_bind_image(dev, i, m, at);
    if (r == VK_SUCCESS) bound_image(dev, i, m);
    return r;
}
static VkResult VKAPI_CALL room_bind_buffer2(VkDevice dev, uint32_t n, const VkBindBufferMemoryInfo *in) {
    const VkResult r = g_bind_buffer2(dev, n, in);
    for (uint32_t i = 0; r == VK_SUCCESS && i < n; i++) bound_buffer(dev, in[i].buffer, in[i].memory);
    return r;
}
static VkResult VKAPI_CALL room_bind_image2(VkDevice dev, uint32_t n, const VkBindImageMemoryInfo *in) {
    const VkResult r = g_bind_image2(dev, n, in);
    for (uint32_t i = 0; r == VK_SUCCESS && i < n; i++) bound_image(dev, in[i].image, in[i].memory);
    return r;
}
static void VKAPI_CALL room_destroy_buffer(VkDevice dev, VkBuffer b, const VkAllocationCallbacks *a) { gone((uint64_t)b), g_destroy_buffer(dev, b, a); }
static void VKAPI_CALL room_destroy_image(VkDevice dev, VkImage i, const VkAllocationCallbacks *a) { gone((uint64_t)i), g_destroy_image(dev, i, a); }

void bg3_vk_room_device(VkDevice dev, PFN_vkGetDeviceProcAddr get) {
    if (!every()) return;
    g_ask_buffer = (PFN_vkGetBufferMemoryRequirements)get(dev, "vkGetBufferMemoryRequirements");
    g_ask_image = (PFN_vkGetImageMemoryRequirements)get(dev, "vkGetImageMemoryRequirements");
}
PFN_vkVoidFunction bg3_vk_room_function(const char *name, PFN_vkVoidFunction host) {
    if (!host || !every()) return host; // the game asks before there is a device
#define TAKE(n, was, with) if (!strcmp(name, n)) return was = (__typeof__(was))host, (PFN_vkVoidFunction)with
    TAKE("vkAllocateMemory", g_alloc, room_alloc);
    TAKE("vkFreeMemory", g_free, room_free);
    TAKE("vkCreateImage", g_image, room_image);
    TAKE("vkCreateBuffer", g_buffer, room_buffer);
    TAKE("vkBindBufferMemory", g_bind_buffer, room_bind_buffer);
    TAKE("vkBindImageMemory", g_bind_image, room_bind_image);
    if (!strncmp(name, "vkBindBufferMemory2", 19)) return g_bind_buffer2 = (PFN_vkBindBufferMemory2)host, (PFN_vkVoidFunction)room_bind_buffer2;
    if (!strncmp(name, "vkBindImageMemory2", 18)) return g_bind_image2 = (PFN_vkBindImageMemory2)host, (PFN_vkVoidFunction)room_bind_image2;
    TAKE("vkDestroyBuffer", g_destroy_buffer, room_destroy_buffer);
    TAKE("vkDestroyImage", g_destroy_image, room_destroy_image);
#undef TAKE
    return host;
}
static int larger_block(const void *a, const void *b) { return ((const Block *)a)->size < ((const Block *)b)->size ? 1 : ((const Block *)a)->size > ((const Block *)b)->size ? -1 : 0; }
typedef struct { uint32_t usage, type, many; int size; uint64_t much; } Kind; // buffers of one use, kind of memory and size (a power of two)
static int larger_kind(const void *a, const void *b) { return ((const Kind *)a)->much < ((const Kind *)b)->much ? 1 : ((const Kind *)a)->much > ((const Kind *)b)->much ? -1 : 0; }
static void print_buffers(void) { // with g_lock
    static Kind kind[512];
    int n = 0;
    for (uint32_t i = 0; i < OBJECTS; i++) {
        const Object *o = &g_object[i];
        if (o->object <= 1 || !o->memory || o->image) continue;
        const Block *b = block(o->memory, 0);
        const Kind is = {o->usage, b ? b->type : 99, 0, o->size ? 63 - __builtin_clzll(o->size) : 0, 0};
        int k = 0;
        while (k < n && (kind[k].usage != is.usage || kind[k].type != is.type || kind[k].size != is.size)) k++;
        if (k == 512) continue;
        if (k == n) kind[n++] = is;
        kind[k].many++, kind[k].much += o->size;
    }
    qsort(kind, (size_t)n, sizeof *kind, larger_kind);
    for (int i = 0; i < n && i < SHOWN; i++) fprintf(stderr, "[room]   buffers of use 0x%x in type %u, from %.1f KiB on: %u of %.1f MiB\n", kind[i].usage, kind[i].type,
                                                     (double)(1ull << kind[i].size) / 1024, kind[i].many, (double)kind[i].much / 1048576);
}
void bg3_vk_room_print(void) {
    Block big[SHOWN];
    Object top[SHOWN];
    int nb = 0, nt = 0;
    uint64_t taken = 0, used = 0, images = 0, buffers = 0;
    uint32_t blocks = 0, many[5][2] = {0};
    uint64_t much[5][2] = {0}; // images by size, and whether something is drawn into them
    static const uint32_t least[5] = {4096, 2048, 1024, 512, 0};
    pthread_mutex_lock(&g_lock);
    for (uint32_t i = 0; i < BLOCKS; i++) {
        const Block *b = &g_block[i];
        if (!b->size) continue;
        blocks++, taken += b->size, used += b->bound;
        if (b->size >= BIG && nb < SHOWN) big[nb++] = *b;
    }
    for (uint32_t i = 0; i < OBJECTS; i++) {
        const Object *o = &g_object[i];
        if (o->object <= 1 || !o->memory) continue;
        *(o->image ? &images : &buffers) += o->size;
        if (o->image) {
            const uint32_t side = o->w > o->h ? o->w : o->h;
            const int drawn = (o->usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT)) != 0;
            int c = 0;
            while (side < least[c]) c++;
            many[c][drawn]++, much[c][drawn] += o->size;
        }
        if (!o->image || (nt == SHOWN && o->size <= top[nt - 1].size)) continue;
        int k = nt < SHOWN ? nt++ : nt - 1;
        for (; k && top[k - 1].size < o->size; k--) top[k] = top[k - 1];
        top[k] = *o;
    }
    print_buffers();
    pthread_mutex_unlock(&g_lock);
    qsort(big, (size_t)nb, sizeof *big, larger_block);
    fprintf(stderr, "[room] %u blocks, %llu MiB; bound: images %llu MiB, buffers %llu MiB; nothing in %lld MiB\n", blocks, (unsigned long long)taken >> 20,
            (unsigned long long)images >> 20, (unsigned long long)buffers >> 20, ((long long)taken - (long long)used) >> 20);
    for (int c = 0; c < 5; c++) fprintf(stderr, "[room]   images from %u pixels on: %u textures of %llu MiB, %u drawn into of %llu MiB\n", least[c], many[c][0], (unsigned long long)much[c][0] >> 20,
                                        many[c][1], (unsigned long long)much[c][1] >> 20);
    for (int i = 0; i < nb; i++) fprintf(stderr, "[room]   block %.1f MiB of type %u: %.1f MiB bound, %u objects\n", (double)big[i].size / 1048576, big[i].type, (double)big[i].bound / 1048576, big[i].objects);
    for (int i = 0; i < nt; i++) fprintf(stderr, "[room]   image %.1f MiB: %ux%ux%u, %u mips, %u layers, format %d, usage 0x%x\n", (double)top[i].size / 1048576, top[i].w, top[i].h, top[i].d, top[i].mips, top[i].layers, top[i].format, top[i].usage);
}
void bg3_vk_room_frame(void) {
    static uint32_t frame;
    if (every() && !(++frame % every())) bg3_vk_room_print();
}
