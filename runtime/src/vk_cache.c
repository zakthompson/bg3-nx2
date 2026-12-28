// Keeps compiled shaders between runs. The game saves its pipeline cache only when it ends in an orderly way, which on a
// console it rarely does. So the driver's cache is loaded from a file of our own, and saved whenever it has grown and
// compiling has stopped for a moment. The driver itself rejects data from another driver or GPU.
//
// BG3_DRIVER_SHADERS=1: the game gets no such cache at all, only an empty handle, which Vulkan allows everywhere. For the console, whose driver keeps
// a store of its own on the card and reads single shaders from it when they are asked for. The cache holds all of them in memory a second time, 120 MiB in
// one piece when it is saved, and in Act 3 no such piece is left, so that shaders built there were lost.
#include "../../platform/os/os.h"
#include "../../platform/os/vulkan.h"
#include "bg3_cpu.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define LOG(...) (fprintf(stderr, "[shader cache] " __VA_ARGS__), fputc('\n', stderr))
extern char g_bg3_user_dir[512];

typedef struct { char magic[8]; uint64_t size, sum; } Header;
static const char MAGIC[8] = "BG3NXPC1";
enum { CACHES = 8, EVERY_S = 10, AT_MOST_EVERY_S = 300 };
typedef struct {
    VkDevice dev;
    VkPipelineCache cache; // null: this slot is free
    size_t seen, saved; // sizes: at the last look, and in the file
    uint64_t saved_at;
} Kept;
static Kept g_kept[CACHES];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static PFN_vkGetPipelineCacheData g_get;
static int g_watching;

static uint64_t sum(const uint8_t *p, size_t n) {
    uint64_t h = 0xcbf29ce484222325, w;
    for (; n >= 8; p += 8, n -= 8) memcpy(&w, p, 8), h = (h ^ w) * 0x100000001b3, h ^= h >> 32;
    for (; n; p++, n--) h = (h ^ *p) * 0x100000001b3;
    return h;
}
static void path_of(int slot, char *out, size_t n) { snprintf(out, n, "%s/pipelines-%d.bin", g_bg3_user_dir, slot); }

static void *load(int slot, size_t *size) {
    char path[600];
    path_of(slot, path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) { // perhaps the program ended just before the new file got its name
        strcat(path, ".new");
        if (!(f = fopen(path, "rb"))) return NULL;
    }
    Header h;
    void *data = NULL;
    struct stat st;
    if (fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.magic, MAGIC, 8) && !fstat(fileno(f), &st) &&
        (uint64_t)st.st_size == sizeof h + h.size && (data = malloc(h.size)) &&
        (fread(data, 1, h.size, f) != h.size || sum(data, h.size) != h.sum)) {
        free(data);
        data = NULL;
    }
    fclose(f);
    if (!data) LOG("%s is damaged; starting again", path);
    else *size = h.size;
    return data;
}

// With the lock held, so that the cache isn't destroyed meanwhile. Compiling goes on: the driver locks for itself.
static void save(Kept *k) {
    size_t n = 0;
    if (g_get(k->dev, k->cache, &n, NULL) != VK_SUCCESS || !n) return;
    uint8_t *data = malloc(n);
    if (!data) return;
    uint64_t start = os_monotonic_ns();
    VkResult r = g_get(k->dev, k->cache, &n, data);
    if (r == VK_SUCCESS || r == VK_INCOMPLETE) { // incomplete: it grew since; what is there is valid
        char path[600], tmp[610];
        path_of((int)(k - g_kept), path, sizeof path);
        snprintf(tmp, sizeof tmp, "%s.new", path);
        Header h = {.size = n, .sum = sum(data, n)};
        memcpy(h.magic, MAGIC, 8);
        FILE *f = fopen(tmp, "wb");
        int ok = f && fwrite(&h, sizeof h, 1, f) == 1 && fwrite(data, 1, n, f) == n;
        if (f && fclose(f)) ok = 0;
        if (ok) {
            unlink(path); // the console's file system doesn't replace files when renaming
            ok = rename(tmp, path) == 0;
        }
        if (ok) LOG("saved %zu KiB in %llu ms", n >> 10, (unsigned long long)((os_monotonic_ns() - start) / 1000000));
        else LOG("couldn't write %s", path);
        k->saved = n; // also after a failure: no use in trying every time
        k->saved_at = os_monotonic_ns();
    }
    free(data);
}
static void watch(void *unused) {
    (void)unused;
    os_thread_name("shader cache");
    for (;;) {
        os_sleep_ns(EVERY_S * 1000000000ull);
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < CACHES; i++) {
            Kept *k = &g_kept[i];
            size_t n = 0;
            if (!k->cache || g_get(k->dev, k->cache, &n, NULL) != VK_SUCCESS) continue;
            int quiet = n == k->seen;
            k->seen = n;
            // Much new: as soon as it is quiet. A little: now and then.
            int much = n > k->saved + k->saved / 20;
            if (n != k->saved && quiet && (much || os_monotonic_ns() - k->saved_at > AT_MOST_EVERY_S * 1000000000ull)) save(k);
        }
        pthread_mutex_unlock(&g_lock);
    }
}

void vk_cache_save(void) {
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < CACHES; i++) {
        size_t n = 0;
        if (g_kept[i].cache && g_get(g_kept[i].dev, g_kept[i].cache, &n, NULL) == VK_SUCCESS && n != g_kept[i].saved) save(&g_kept[i]);
    }
    pthread_mutex_unlock(&g_lock);
}

static int none(void) {
    static int is = -1;
    if (is < 0) { const char *e = getenv("BG3_DRIVER_SHADERS"); is = e && *e == '1'; }
    return is;
}
// The two others that take a cache. Unlike when creating pipelines, an empty handle isn't allowed there.
int32_t vk_cache_data(SeCpu *c, void *host_fn) {
    if (SYSV_ARG1(c)) return sysv_ret(c, (uint64_t)(int64_t)((PFN_vkGetPipelineCacheData)host_fn)((VkDevice)(uintptr_t)SYSV_ARG0(c), (VkPipelineCache)(uintptr_t)SYSV_ARG1(c), (size_t *)(uintptr_t)SYSV_ARG2(c), (void *)(uintptr_t)SYSV_ARG3(c)));
    *(size_t *)(uintptr_t)SYSV_ARG2(c) = 0;
    return sysv_ret(c, VK_SUCCESS);
}
int32_t vk_cache_merge(SeCpu *c, void *host_fn) {
    if (!SYSV_ARG1(c) || none()) return sysv_ret(c, VK_SUCCESS); // all of them are empty handles then
    return sysv_ret(c, (uint64_t)(int64_t)((PFN_vkMergePipelineCaches)host_fn)((VkDevice)(uintptr_t)SYSV_ARG0(c), (VkPipelineCache)(uintptr_t)SYSV_ARG1(c), (uint32_t)SYSV_ARG2(c), (const VkPipelineCache *)(uintptr_t)SYSV_ARG3(c)));
}
int32_t vk_cache_create(SeCpu *c, void *host_fn) {
    VkDevice dev = (VkDevice)(uintptr_t)SYSV_ARG0(c);
    VkPipelineCacheCreateInfo info = *(const VkPipelineCacheCreateInfo *)(uintptr_t)SYSV_ARG1(c);
    VkPipelineCache *out = (VkPipelineCache *)(uintptr_t)SYSV_ARG3(c);
    if (none()) {
        *out = VK_NULL_HANDLE;
        LOG("none for the game: the driver's own store is used");
        return sysv_ret(c, VK_SUCCESS);
    }
    PFN_vkCreatePipelineCache create = (PFN_vkCreatePipelineCache)host_fn;

    pthread_mutex_lock(&g_lock);
    int slot = 0;
    while (slot < CACHES && g_kept[slot].cache) slot++;
    void *data = NULL;
    size_t size = 0;
    int ours = slot < CACHES && g_get && !(info.flags & VK_PIPELINE_CACHE_CREATE_EXTERNALLY_SYNCHRONIZED_BIT);
    if (ours && !info.initialDataSize && (data = load(slot, &size))) info.initialDataSize = size, info.pInitialData = data;
    VkResult r = create(dev, &info, NULL, out);
    if (r != VK_SUCCESS && data) { // not ours to insist on
        info.initialDataSize = 0, info.pInitialData = NULL;
        r = create(dev, &info, NULL, out);
    }
    free(data);
    if (r == VK_SUCCESS && ours) {
        size_t n = 0;
        g_get(dev, *out, &n, NULL);
        g_kept[slot] = (Kept){.dev = dev, .cache = *out, .seen = n, .saved = n, .saved_at = os_monotonic_ns()};
        LOG("cache %d: %zu KiB from %s, %zu KiB in use", slot, info.initialDataSize >> 10, data ? "our file" : "the game", n >> 10);
        if (!g_watching) g_watching = os_thread_start(watch, NULL, 0x20000) == 0;
    }
    pthread_mutex_unlock(&g_lock);
    return sysv_ret(c, (uint64_t)(int64_t)r);
}
int32_t vk_cache_destroy(SeCpu *c, void *host_fn) {
    VkPipelineCache cache = (VkPipelineCache)(uintptr_t)SYSV_ARG1(c);
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < CACHES; i++) {
        size_t n = 0;
        if (!cache || g_kept[i].cache != cache) continue;
        if (g_get(g_kept[i].dev, cache, &n, NULL) == VK_SUCCESS && n != g_kept[i].saved) save(&g_kept[i]);
        g_kept[i].cache = VK_NULL_HANDLE;
    }
    ((PFN_vkDestroyPipelineCache)host_fn)((VkDevice)(uintptr_t)SYSV_ARG0(c), cache, NULL);
    pthread_mutex_unlock(&g_lock);
    return sysv_ret(c, 0);
}
void vk_cache_init(PFN_vkGetPipelineCacheData get) { g_get = get; }
