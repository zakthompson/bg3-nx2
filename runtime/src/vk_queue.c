// The console's driver has eight places for submissions that aren't finished, and vkQueueSubmit waits while all are taken. The
// game's four loading threads submit every texture by itself and wait for it, in the same queue as the picture, so each upload
// has a place for as long as the pictures before it take. The thread that draws then waits in the middle of its frame.
//
// So an upload only goes to the driver by itself while few submissions are unfinished. Else it is held, and joins the game's next
// submission as part of it, before the game's own command buffers: the order stays the same. What the driver signals then is a
// fence of ours; the game's fences stand for it (g_stand) until they are reset or destroyed, and never get to the driver.
//
// Nobody waits forever for something held: whoever waits for it or asks for it sends it as soon as there is room, which there is
// once the graphics chip is done with the rest; and at once if it is the thread that draws, as nobody else would send it.
//
// Two locks, first g_queue_lock, then g_lock. The driver may wait for the graphics chip under the first, never under the second.
#include "vk_queue.h"
#include "vk_ab.h"
#include "vk_wait.h"
#include "../../platform/os/os.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

enum { ROOM = 3, SMALL = 4, HELD = 256 }; // unfinished submissions; command buffers of an upload; of all that are held
typedef struct Group { // uploads that go together
    struct Group *next; // of the free ones
    VkFence fence;
    uint32_t users; // the fences that stand for it, and its place among the unfinished ones
    int sent;
    VkResult result;
} Group;
typedef struct { VkFence fence; Group *group; } Entry;
typedef struct { Entry *e; uint32_t n, room; } List;

static pthread_mutex_t g_queue_lock = PTHREAD_MUTEX_INITIALIZER, g_lock = PTHREAD_MUTEX_INITIALIZER;
static VkDevice g_dev;
static VkQueue g_queue; // the only one whose uploads are held: the first
static List g_stand;    // the game's fences whose work went, or will go, with a group
static List g_unfinished; // in their order; with the game's own fence or a group
static Group *g_free, *g_next; // g_next: of what is held
static VkCommandBuffer g_held[HELD];
static uint32_t g_held_n;
static _Thread_local int t_draws; // this thread makes the large submissions

static PFN_vkCreateFence g_create;
static PFN_vkQueueSubmit g_submit;
static PFN_vkQueueSubmit2 g_submit2;
static PFN_vkWaitForFences g_wait;
static PFN_vkGetFenceStatus g_status;
static PFN_vkResetFences g_reset;
static PFN_vkDestroyFence g_destroy;
static PFN_vkQueueWaitIdle g_queue_idle;
static PFN_vkDeviceWaitIdle g_device_idle;
static PFN_vkQueueBindSparse g_bind;

int bg3_vk_queue_on(void) {
    static int v = -1;
    if (v < 0) v = getenv("BG3_MERGE_UPLOADS") && atoi(getenv("BG3_MERGE_UPLOADS"));
    return v;
}
void bg3_vk_queue_lock(void) { if (bg3_vk_queue_on()) pthread_mutex_lock(&g_queue_lock); }
void bg3_vk_queue_unlock(void) { if (bg3_vk_queue_on()) pthread_mutex_unlock(&g_queue_lock); }

// ---- With g_lock
static int add(List *l, VkFence f, Group *g) {
    if (l->n == l->room) {
        const uint32_t room = l->room ? l->room * 2 : 64;
        Entry *e = realloc(l->e, room * sizeof *e);
        if (!e) return 0;
        l->e = e, l->room = room;
    }
    l->e[l->n++] = (Entry){f, g};
    if (g) g->users++;
    return 1;
}
static void leave(Group *g) {
    if (!g || --g->users) return;
    g_reset(g_dev, 1, &g->fence); // its work is done: it isn't among the unfinished ones any more
    g->next = g_free, g_free = g;
}
static void take_out(List *l, uint32_t i) {
    Group *g = l->e[i].group;
    memmove(l->e + i, l->e + i + 1, (--l->n - i) * sizeof *l->e);
    leave(g);
}
static Group *stands_for(VkFence f) {
    for (uint32_t i = 0; i < g_stand.n; i++) if (g_stand.e[i].fence == f) return g_stand.e[i].group;
    return NULL;
}
static Group *next_group(void) {
    if (g_next) return g_next;
    Group *g = g_free;
    if (g) g_free = g->next;
    else {
        const VkFenceCreateInfo info = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (!(g = malloc(sizeof *g))) return NULL;
        if (g_create(g_dev, &info, NULL, &g->fence)) {
            free(g);
            return NULL;
        }
    }
    *g = (Group){.fence = g->fence};
    return g_next = g;
}
static int room(void) {
    while (g_unfinished.n && g_status(g_dev, g_unfinished.e[0].group ? g_unfinished.e[0].group->fence : g_unfinished.e[0].fence) != VK_NOT_READY)
        take_out(&g_unfinished, 0);
    return g_unfinished.n < ROOM;
}

// ---- Sending
// One submission of the game, in either of its two forms, or none: then only what is held.
typedef struct { uint32_t n; const VkSubmitInfo *one; const VkSubmitInfo2 *two; } Work;
static int can_join(const VkBaseInStructure *next) { // these say nothing about the command buffers
    for (; next; next = next->pNext) if (next->sType != VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO) return 0;
    return 1;
}
static VkResult call(VkQueue q, Work w, const VkCommandBuffer *held, uint32_t held_n, VkFence fence) {
    if (!held_n) return w.two ? g_submit2(q, w.n, w.two, fence) : g_submit(q, w.n, w.one, fence);
    const uint32_t batches = w.n + 1;
    if (w.two || !g_submit) {
        VkCommandBufferSubmitInfo mine[HELD], *all = mine;
        // Not together if the game's waits for something: that may be something that needs the uploads first.
        const int join = w.n && !w.two[0].waitSemaphoreInfoCount && !w.two[0].flags && can_join(w.two[0].pNext);
        const uint32_t own = join ? w.two[0].commandBufferInfoCount : 0;
        VkSubmitInfo2 *s = malloc(batches * sizeof *s);
        if (held_n + own > HELD) all = malloc((held_n + own) * sizeof *all);
        VkResult r = VK_ERROR_OUT_OF_HOST_MEMORY;
        if (s && all) {
            for (uint32_t i = 0; i < held_n; i++) all[i] = (VkCommandBufferSubmitInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = held[i]};
            if (own) memcpy(all + held_n, w.two[0].pCommandBufferInfos, own * sizeof *all);
            s[0] = join ? w.two[0] : (VkSubmitInfo2){.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
            s[0].commandBufferInfoCount = held_n + own, s[0].pCommandBufferInfos = all;
            const uint32_t rest = w.n - (uint32_t)join;
            if (rest) memcpy(s + 1, w.two + join, rest * sizeof *s);
            r = g_submit2(q, 1 + rest, s, fence);
        }
        free(s);
        if (all != mine) free(all);
        return r;
    }
    VkCommandBuffer mine[HELD * 2], *all = mine;
    const int join = w.n && !w.one[0].waitSemaphoreCount && can_join(w.one[0].pNext);
    const uint32_t own = join ? w.one[0].commandBufferCount : 0;
    VkSubmitInfo *s = malloc(batches * sizeof *s);
    if (held_n + own > HELD * 2) all = malloc((held_n + own) * sizeof *all);
    VkResult r = VK_ERROR_OUT_OF_HOST_MEMORY;
    if (s && all) {
        memcpy(all, held, held_n * sizeof *all);
        if (own) memcpy(all + held_n, w.one[0].pCommandBuffers, own * sizeof *all);
        s[0] = join ? w.one[0] : (VkSubmitInfo){.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO};
        s[0].commandBufferCount = held_n + own, s[0].pCommandBuffers = all;
        const uint32_t rest = w.n - (uint32_t)join;
        if (rest) memcpy(s + 1, w.one + join, rest * sizeof *s);
        r = g_submit(q, 1 + rest, s, fence);
    }
    free(s);
    if (all != mine) free(all);
    return r;
}
// Sends what is held and the game's work after it. With g_queue_lock.
static VkResult send(VkQueue q, Work w, VkFence fence) {
    VkCommandBuffer held[HELD];
    pthread_mutex_lock(&g_lock);
    Group *g = g_next;
    const uint32_t n = g_held_n;
    memcpy(held, g_held, n * sizeof *held);
    g_held_n = 0, g_next = NULL;
    if (g) g->users++; // so that it stays while it is on its way
    int stands = g && fence && add(&g_stand, fence, g);
    pthread_mutex_unlock(&g_lock);
    if (!g && !w.n && !fence) return VK_SUCCESS;
    VkResult r = VK_ERROR_OUT_OF_HOST_MEMORY;
    if (!g || !fence || stands) {
        r = !g && !w.n ? (g_submit ? g_submit(q, 0, NULL, fence) : g_submit2(q, 0, NULL, fence))
          : g && !n && !w.n ? (g_submit ? g_submit(q, 0, NULL, g->fence) : g_submit2(q, 0, NULL, g->fence))
          : call(q, w, held, n, g ? g->fence : fence);
    }
    pthread_mutex_lock(&g_lock);
    if (!r && (g || fence) && !add(&g_unfinished, fence, g) && g) g->users++; // without memory: never used again
    if (g && r && stands) // the game's submission didn't take place, so its fence stands for nothing
        for (uint32_t i = 0; i < g_stand.n; i++)
            if (g_stand.e[i].fence == fence) { take_out(&g_stand, i); break; }
    if (g && r && r != VK_ERROR_DEVICE_LOST) { // held again, before what has come since
        if (g_held_n + n <= HELD && !g_next) g_next = g;
        else if (g_held_n + n <= HELD)
            for (uint32_t i = 0; i < g_stand.n; i++) // one group for both
                if (g_stand.e[i].group == g_next) g_stand.e[i].group = g, g->users++, g_next->users--;
        if (g_held_n + n <= HELD) {
            if (g_next != g) { Group *old = g_next; g_next = g; old->users = 1, leave(old); }
            memmove(g_held + n, g_held, g_held_n * sizeof *g_held);
            memcpy(g_held, held, n * sizeof *held);
            g_held_n += n;
        } else g->sent = 1, g->result = r;
    } else if (g) g->sent = 1, g->result = r;
    if (g && g != g_next) leave(g);
    else if (g) g->users--;
    pthread_mutex_unlock(&g_lock);
    return r;
}
static VkResult send_held(void) {
    pthread_mutex_lock(&g_queue_lock);
    const VkResult r = send(__atomic_load_n(&g_queue, __ATOMIC_RELAXED), (Work){0}, VK_NULL_HANDLE);
    pthread_mutex_unlock(&g_queue_lock);
    return r;
}
// The game's submission. `buffers` has the command buffers of an upload; NULL: it isn't one.
static VkResult submit(VkQueue q, Work w, VkFence fence, const VkCommandBuffer *buffers, uint32_t count) {
    if (buffers && !count && !fence) return VK_SUCCESS; // nothing at all
    pthread_mutex_lock(&g_lock);
    const int other = !g_dev || (g_queue && g_queue != q);
    if (!other && !g_queue) __atomic_store_n(&g_queue, q, __ATOMIC_RELAXED);
    int held = 0;
    if (!other && buffers && !bg3_ab_off("merge") && (g_next || !room()) && g_held_n + count <= HELD) {
        Group *g = next_group();
        if (g && (!fence || add(&g_stand, fence, g))) {
            for (uint32_t i = 0; i < count; i++) g_held[g_held_n++] = buffers[i];
            held = 1;
        }
    }
    const int now = held && room();
    pthread_mutex_unlock(&g_lock);
    if (held && !now) return VK_SUCCESS;
    if (!held && !buffers) t_draws = 1;
    if (held) { // there is room by now. If it can't be sent it stays held, and who waits for it hears of it.
        if (!pthread_mutex_trylock(&g_queue_lock)) send(q, (Work){0}, VK_NULL_HANDLE), pthread_mutex_unlock(&g_queue_lock);
        return VK_SUCCESS;
    }
    pthread_mutex_lock(&g_queue_lock);
    const VkResult r = !other ? send(q, w, fence) : w.two ? g_submit2(q, w.n, w.two, fence) : g_submit(q, w.n, w.one, fence);
    pthread_mutex_unlock(&g_queue_lock);
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL queue_submit(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence fence) {
    VkCommandBuffer b[SMALL + 1];
    uint32_t count = 0;
    int small = 1;
    for (uint32_t i = 0; i < n && small; i++) {
        small = !s[i].pNext && !s[i].waitSemaphoreCount && !s[i].signalSemaphoreCount && count + s[i].commandBufferCount <= SMALL;
        for (uint32_t k = 0; small && k < s[i].commandBufferCount; k++) b[count++] = s[i].pCommandBuffers[k];
    }
    return submit(q, (Work){n, s, NULL}, fence, small ? b : NULL, count);
}
static VKAPI_ATTR VkResult VKAPI_CALL queue_submit2(VkQueue q, uint32_t n, const VkSubmitInfo2 *s, VkFence fence) {
    VkCommandBuffer b[SMALL + 1];
    uint32_t count = 0;
    int small = 1;
    for (uint32_t i = 0; i < n && small; i++) {
        small = !s[i].pNext && !s[i].flags && !s[i].waitSemaphoreInfoCount && !s[i].signalSemaphoreInfoCount && count + s[i].commandBufferInfoCount <= SMALL;
        for (uint32_t k = 0; small && k < s[i].commandBufferInfoCount; k++) {
            small = !s[i].pCommandBufferInfos[k].pNext && s[i].pCommandBufferInfos[k].deviceMask <= 1;
            b[count++] = s[i].pCommandBufferInfos[k].commandBuffer;
        }
    }
    return submit(q, (Work){n, NULL, s}, fence, small ? b : NULL, count);
}

// ---- Fences
static uint64_t left(uint64_t end) {
    const uint64_t now = os_monotonic_ns();
    return end == UINT64_MAX ? UINT64_MAX : end > now ? end - now : 0;
}
static VkResult ask(VkFence f) { // never waits for the graphics chip
    pthread_mutex_lock(&g_lock);
    Group *g = stands_for(f);
    const int mine = g && !g->sent && room();
    VkResult r = !g ? g_status(g_dev, f) : !g->sent ? VK_NOT_READY : g->result ? g->result : g_status(g_dev, g->fence);
    pthread_mutex_unlock(&g_lock);
    if (mine && !pthread_mutex_trylock(&g_queue_lock)) { // else somebody submits just now, and takes it along
        const VkResult sent = send(__atomic_load_n(&g_queue, __ATOMIC_RELAXED), (Work){0}, VK_NULL_HANDLE);
        pthread_mutex_unlock(&g_queue_lock);
        if (sent) r = sent;
    }
    return r;
}
static VkResult wait_one(VkFence f, uint64_t end) {
    for (;;) {
        pthread_mutex_lock(&g_lock);
        Group *g = stands_for(f);
        const int sent = !g || g->sent;
        const VkFence real = g ? g->fence : f; // stays as it is: the game may not reset a fence that it waits for
        VkResult r = g && sent ? g->result : VK_SUCCESS;
        const int mine = !sent && !t_draws && room();
        pthread_mutex_unlock(&g_lock);
        if (r) return r;
        const uint64_t time = left(end);
        if (sent) { // in pieces if it isn't ours, as the game may still submit it, and that may be held
            const uint64_t piece = 20000000;
            r = bg3_vk_wait(g_status, g_dev, 1, &real, VK_TRUE, g || time < piece ? time : piece); // see there why not g_wait
            if (r != VK_TIMEOUT || g || time <= piece) return r;
            continue;
        }
        if (t_draws) r = send_held();
        else if (mine && !pthread_mutex_trylock(&g_queue_lock)) {
            r = send(__atomic_load_n(&g_queue, __ATOMIC_RELAXED), (Work){0}, VK_NULL_HANDLE);
            pthread_mutex_unlock(&g_queue_lock);
        } else {
            if (!time) return VK_TIMEOUT;
            os_sleep_ns(time < 500000 ? time : 500000);
        }
        if (r) return r;
    }
}
static VKAPI_ATTR VkResult VKAPI_CALL queue_wait(VkDevice d, uint32_t n, const VkFence *f, VkBool32 all, uint64_t timeout) {
    if (d != g_dev) return g_wait(d, n, f, all, timeout);
    const uint64_t now = os_monotonic_ns(), end = timeout > UINT64_MAX - now ? UINT64_MAX : now + timeout;
    if (all || n == 1) {
        for (uint32_t i = 0; i < n; i++) {
            const VkResult r = wait_one(f[i], end);
            if (r) return r;
        }
        return VK_SUCCESS;
    }
    for (;;) { // any of several
        for (uint32_t i = 0; i < n; i++) {
            const VkResult r = ask(f[i]);
            if (r != VK_NOT_READY) return r;
        }
        if (t_draws) {
            const VkResult r = send_held();
            if (r) return r;
        }
        const uint64_t time = left(end);
        if (!time) return VK_TIMEOUT;
        os_sleep_ns(time < 200000 ? time : 200000);
    }
}
static VKAPI_ATTR VkResult VKAPI_CALL queue_status(VkDevice d, VkFence f) { return d == g_dev ? ask(f) : g_status(d, f); }
static void forget(VkFence f) { // with g_lock. It is unsignalled or gone after this.
    for (uint32_t i = 0; i < g_stand.n; i++)
        if (g_stand.e[i].fence == f) { take_out(&g_stand, i); break; }
    for (uint32_t i = 0; i < g_unfinished.n;)
        if (!g_unfinished.e[i].group && g_unfinished.e[i].fence == f) take_out(&g_unfinished, i);
        else i++;
}
static VKAPI_ATTR VkResult VKAPI_CALL queue_reset(VkDevice d, uint32_t n, const VkFence *f) {
    pthread_mutex_lock(&g_lock);
    for (uint32_t i = 0; i < n; i++) forget(f[i]);
    const VkResult r = g_reset(d, n, f);
    pthread_mutex_unlock(&g_lock);
    return r;
}
static VKAPI_ATTR void VKAPI_CALL queue_destroy(VkDevice d, VkFence f, const VkAllocationCallbacks *a) {
    pthread_mutex_lock(&g_lock);
    if (f) forget(f);
    pthread_mutex_unlock(&g_lock);
    g_destroy(d, f, a);
}
static VKAPI_ATTR VkResult VKAPI_CALL queue_idle(VkQueue q) {
    const VkResult r = q == __atomic_load_n(&g_queue, __ATOMIC_RELAXED) ? send_held() : VK_SUCCESS;
    return r ? r : g_queue_idle(q);
}
static VKAPI_ATTR VkResult VKAPI_CALL device_idle(VkDevice d) {
    const VkResult r = d == g_dev && __atomic_load_n(&g_queue, __ATOMIC_RELAXED) ? send_held() : VK_SUCCESS;
    return r ? r : g_device_idle(d);
}
static VKAPI_ATTR VkResult VKAPI_CALL queue_bind(VkQueue q, uint32_t n, const VkBindSparseInfo *b, VkFence f) {
    VkResult r = q == __atomic_load_n(&g_queue, __ATOMIC_RELAXED) ? send_held() : VK_SUCCESS;
    if (r) return r;
    pthread_mutex_lock(&g_queue_lock);
    r = g_bind(q, n, b, f);
    pthread_mutex_unlock(&g_queue_lock);
    return r;
}

void bg3_vk_queue_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev) {
    if (!bg3_vk_queue_on() || g_dev) return;
    g_create = (PFN_vkCreateFence)gdpa(dev, "vkCreateFence");
    // The game may not have asked for all of them.
    if (!g_reset) g_reset = (PFN_vkResetFences)gdpa(dev, "vkResetFences");
    if (!g_status) g_status = (PFN_vkGetFenceStatus)gdpa(dev, "vkGetFenceStatus");
    if (g_create && g_reset && g_status) g_dev = dev;
}
PFN_vkVoidFunction bg3_vk_queue_function(const char *name, PFN_vkVoidFunction driver) {
    if (!bg3_vk_queue_on() || !driver) return driver;
#define OURS(vk, to, ours) if (!strcmp(name, #vk)) return to = (PFN_##vk)driver, (PFN_vkVoidFunction)ours
    OURS(vkQueueSubmit, g_submit, queue_submit);
    OURS(vkQueueSubmit2, g_submit2, queue_submit2);
    OURS(vkQueueSubmit2KHR, g_submit2, queue_submit2);
    OURS(vkWaitForFences, g_wait, queue_wait);
    OURS(vkGetFenceStatus, g_status, queue_status);
    OURS(vkResetFences, g_reset, queue_reset);
    OURS(vkDestroyFence, g_destroy, queue_destroy);
    OURS(vkQueueWaitIdle, g_queue_idle, queue_idle);
    OURS(vkDeviceWaitIdle, g_device_idle, device_idle);
    OURS(vkQueueBindSparse, g_bind, queue_bind);
    return driver;
}
