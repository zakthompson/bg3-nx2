// runtime/src/vk_queue.c with a pretend driver: the work stays in the game's order, a fence is signalled exactly when its work
// is done, and nobody waits forever.
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../runtime/src/vk_queue.c"
#include "../runtime/src/vk_wait.c"
int bg3_ab_off(const char *name) { (void)name; return 0; }

// ---- The driver: a chip that does one submission after the other, with eight places
enum { PLACES = 8, IDS = 1 << 20 };
typedef struct { _Atomic int signalled, pending; } Fence;
typedef struct { uint32_t n; uintptr_t *id; Fence *fence; uint64_t ns; } Job;
static Job job[PLACES];
static uint32_t first, jobs, calls, most_jobs;
static pthread_mutex_t chip = PTHREAD_MUTEX_INITIALIZER, using = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static _Atomic uint8_t done[IDS];
static _Atomic int fail_every, fail_with, blocked, stop;
static uintptr_t last_id;

static void *run_chip(void *unused) {
    pthread_mutex_lock(&chip);
    for (;;) {
        while ((!jobs || blocked) && !stop) pthread_cond_wait(&changed, &chip);
        if (stop) break;
        Job j = job[first];
        pthread_mutex_unlock(&chip);
        os_sleep_ns(j.ns);
        for (uint32_t i = 0; i < j.n; i++) {
            assert(j.id[i] > last_id && j.id[i] < IDS); // the order of the game's submissions
            last_id = j.id[i], done[last_id] = 1;
        }
        if (j.fence) j.fence->pending = 0, j.fence->signalled = 1;
        free(j.id);
        pthread_mutex_lock(&chip);
        first = (first + 1) % PLACES, jobs--;
        pthread_cond_broadcast(&changed);
    }
    pthread_mutex_unlock(&chip);
    return unused;
}
static VkResult put(uint32_t n, uintptr_t *id, VkFence f) {
    assert(!pthread_mutex_trylock(&using)); // one at a time, as Vulkan wants
    Fence *fence = (Fence *)f;
    calls++;
    if (fail_with && fail_every && calls % (uint32_t)fail_every == 0) {
        pthread_mutex_unlock(&using), free(id);
        return fail_with;
    }
    if (fence) assert(!fence->signalled && !fence->pending), fence->pending = 1;
    pthread_mutex_lock(&chip);
    while (jobs == PLACES) pthread_cond_wait(&changed, &chip);
    job[(first + jobs++) % PLACES] = (Job){n, id, fence, n > 10 ? 1000000 : 50000};
    if (jobs > most_jobs) most_jobs = jobs;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&chip);
    pthread_mutex_unlock(&using);
    return VK_SUCCESS;
}
static VKAPI_ATTR VkResult VKAPI_CALL drv_submit(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence f) {
    uint32_t k = 0;
    uintptr_t *id = malloc(1000 * sizeof *id);
    (void)q;
    for (uint32_t i = 0; i < n; i++) for (uint32_t c = 0; c < s[i].commandBufferCount; c++) id[k++] = (uintptr_t)s[i].pCommandBuffers[c];
    return put(k, id, f);
}
static VKAPI_ATTR VkResult VKAPI_CALL drv_submit2(VkQueue q, uint32_t n, const VkSubmitInfo2 *s, VkFence f) {
    uint32_t k = 0;
    uintptr_t *id = malloc(1000 * sizeof *id);
    (void)q;
    for (uint32_t i = 0; i < n; i++) for (uint32_t c = 0; c < s[i].commandBufferInfoCount; c++) id[k++] = (uintptr_t)s[i].pCommandBufferInfos[c].commandBuffer;
    return put(k, id, f);
}
static VKAPI_ATTR VkResult VKAPI_CALL drv_wait(VkDevice d, uint32_t n, const VkFence *f, VkBool32 all, uint64_t timeout) {
    (void)d, (void)all;
    assert(n == 1);
    for (uint64_t t0 = os_monotonic_ns(); !((Fence *)*f)->signalled; os_sleep_ns(20000)) if (os_monotonic_ns() - t0 > timeout) return VK_TIMEOUT;
    return VK_SUCCESS;
}
static VKAPI_ATTR VkResult VKAPI_CALL drv_status(VkDevice d, VkFence f) { (void)d; return ((Fence *)f)->signalled ? VK_SUCCESS : VK_NOT_READY; }
static VKAPI_ATTR VkResult VKAPI_CALL drv_reset(VkDevice d, uint32_t n, const VkFence *f) {
    (void)d;
    for (uint32_t i = 0; i < n; i++) assert(!((Fence *)f[i])->pending), ((Fence *)f[i])->signalled = 0;
    return VK_SUCCESS;
}
static VKAPI_ATTR VkResult VKAPI_CALL drv_create(VkDevice d, const VkFenceCreateInfo *i, const VkAllocationCallbacks *a, VkFence *f) {
    (void)d, (void)i, (void)a;
    *f = (VkFence)calloc(1, sizeof(Fence));
    return VK_SUCCESS;
}
static VKAPI_ATTR void VKAPI_CALL drv_destroy(VkDevice d, VkFence f, const VkAllocationCallbacks *a) {
    (void)d, (void)a;
    assert(!f || !((Fence *)f)->pending);
    free((void *)f);
}
static VKAPI_ATTR VkResult VKAPI_CALL drv_idle(VkQueue q) {
    (void)q;
    pthread_mutex_lock(&chip);
    while (jobs) pthread_cond_wait(&changed, &chip);
    pthread_mutex_unlock(&chip);
    return VK_SUCCESS;
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL gdpa(VkDevice d, const char *n) {
    (void)d;
    return !strcmp(n, "vkCreateFence") ? (PFN_vkVoidFunction)drv_create : !strcmp(n, "vkResetFences") ? (PFN_vkVoidFunction)drv_reset : (PFN_vkVoidFunction)drv_status;
}

// ---- The game
static VkDevice const dev = (VkDevice)16;
static VkQueue const queue = (VkQueue)32;
static PFN_vkQueueSubmit submit1;
static PFN_vkQueueSubmit2 submit2;
static PFN_vkWaitForFences wait_for;
static PFN_vkGetFenceStatus status;
static PFN_vkResetFences reset;
static PFN_vkDestroyFence destroy;
static PFN_vkQueueWaitIdle idle;
static pthread_mutex_t game = PTHREAD_MUTEX_INITIALIZER; // it submits from one thread at a time
static uintptr_t next_id = 1;
static int form;
static const VkSemaphore some = (VkSemaphore)48;

static VkResult give(uint32_t n, uint32_t waits, uint32_t signals, VkFence f, uintptr_t *last) {
    VkCommandBuffer b[40];
    VkCommandBufferSubmitInfo b2[40];
    const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    const VkSemaphoreSubmitInfo sem = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .semaphore = some};
    pthread_mutex_lock(&game);
    for (uint32_t i = 0; i < n; i++) b[i] = (VkCommandBuffer)next_id++, b2[i] = (VkCommandBufferSubmitInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = b[i]};
    *last = next_id - 1;
    assert(next_id < IDS);
    const VkSubmitInfo s = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = waits, .pWaitSemaphores = &some, .pWaitDstStageMask = &stage,
                            .commandBufferCount = n, .pCommandBuffers = b, .signalSemaphoreCount = signals, .pSignalSemaphores = &some};
    const VkSubmitInfo2 s2 = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2, .waitSemaphoreInfoCount = waits, .pWaitSemaphoreInfos = &sem, .commandBufferInfoCount = n,
                              .pCommandBufferInfos = b2, .signalSemaphoreInfoCount = signals, .pSignalSemaphoreInfos = &sem};
    const VkResult r = form == 2 ? submit2(queue, 1, &s2, f) : submit1(queue, 1, &s, f);
    pthread_mutex_unlock(&game);
    return r;
}
static void must_give(uint32_t n, uint32_t waits, uint32_t signals, VkFence f, uintptr_t *last) {
    for (VkResult r; (r = give(n, waits, signals, f, last));) assert(r == VK_ERROR_OUT_OF_HOST_MEMORY && fail_every);
}
static VkFence make(void) {
    VkFence f;
    drv_create(dev, NULL, NULL, &f);
    return f;
}
static int rounds = 30; // of each thread; tests run at background priority, where every pause takes long. 400 as an argument for a thorough run
static _Atomic uint32_t uploads;
static _Atomic int drawing;
static void *upload(void *seed) {
    uint32_t r = (uint32_t)(uintptr_t)seed;
    VkFence f = make(), never = make();
    for (int i = 0; i < rounds; i++) {
        uintptr_t id;
        r = r * 1103515245 + 12345;
        const uint32_t kind = r >> 16 & 7;
        must_give(1 + (r >> 20 & 1), 0, 0, f, &id);
        assert(status(dev, f) != VK_SUCCESS || done[id]);
        VkResult w;
        if (kind < 4) while ((w = wait_for(dev, 1, &f, VK_TRUE, UINT64_MAX))) assert(w == VK_ERROR_OUT_OF_HOST_MEMORY);
        else if (kind == 4) while (status(dev, f)) os_sleep_ns(100000);
        else if (kind == 5) while (wait_for(dev, 1, &f, VK_TRUE, r >> 8 & 0xffff)) {}
        else if (kind == 6) while (wait_for(dev, 2, (VkFence[]){never, f}, VK_FALSE, UINT64_MAX)) {}
        else while (wait_for(dev, 2, (VkFence[]){f, f}, VK_TRUE, 1000000)) {}
        assert(done[id] && status(dev, f) == VK_SUCCESS && status(dev, never) == VK_NOT_READY);
        if (kind & 1) reset(dev, 1, &f);
        else destroy(dev, f, NULL), f = make(); // often at the same address
        assert(status(dev, f) == VK_NOT_READY);
        uploads++;
        if (r >> 24 & 1) os_sleep_ns(200000);
    }
    destroy(dev, f, NULL), destroy(dev, never, NULL);
    return NULL;
}
static void *draw(void *unused) {
    VkFence f[2][3];
    uintptr_t id[2][3], none;
    for (int i = 0; i < 6; i++) f[i / 3][i % 3] = make();
    for (uint32_t frame = 0; drawing; frame++) {
        const uint32_t k = frame & 1;
        if (frame > 1) {
            for (VkResult w; (w = wait_for(dev, 3, f[k], VK_TRUE, UINT64_MAX));) assert(w == VK_ERROR_OUT_OF_HOST_MEMORY && fail_every);
            for (int i = 0; i < 3; i++) assert(done[id[k][i]]);
            reset(dev, 3, f[k]);
        }
        must_give(1, 0, 0, f[k][0], &id[k][0]);
        must_give(30, 0, 1, f[k][1], &id[k][1]);
        must_give(0, 0, 0, VK_NULL_HANDLE, &none);
        must_give(2, 1, 2, f[k][2], &id[k][2]);
    }
    fail_every = 0;
    assert(!idle(queue));
    for (int i = 0; i < 6; i++) destroy(dev, f[i / 3][i % 3], NULL);
    return unused;
}
static void all_at_once(int with_draws) {
    pthread_t t[5];
    const uint32_t before = calls, was = uploads;
    drawing = with_draws;
    if (with_draws) pthread_create(&t[4], NULL, draw, NULL);
    for (uintptr_t i = 0; i < 4; i++) pthread_create(&t[i], NULL, upload, (void *)(i * 77 + 5));
    for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
    drawing = 0;
    if (with_draws) pthread_join(t[4], NULL);
    assert(!idle(queue) && uploads - was == 4u * (uint32_t)rounds);
    if (rounds > 100) fprintf(stderr, "form %d, %s: %u calls of the driver for %u uploads\n", form, with_draws ? "drawing" : "loading", calls - before, uploads - was);
}

// ---- One after the other
static void *wait_early(void *f) { // before it is submitted
    assert(!wait_for(dev, 1, f, VK_TRUE, UINT64_MAX) && done[last_id]);
    return NULL;
}
static void *not_drawing(void *unused) { // on a thread that never made a large submission
    VkFence f[6];
    uintptr_t id[6];
    for (int i = 0; i < 6; i++) f[i] = make();
    blocked = 1;
    for (int i = 0; i < 6; i++) assert(!give(1, 0, 0, f[i], &id[i]));
    const uint32_t sent = calls;
    assert(g_held_n == 3 && status(dev, f[5]) == VK_NOT_READY);
    assert(wait_for(dev, 1, &f[5], VK_TRUE, 3000000) == VK_TIMEOUT && wait_for(dev, 1, &f[5], VK_TRUE, 0) == VK_TIMEOUT);
    assert(wait_for(dev, 6, f, VK_FALSE, 1000000) == VK_TIMEOUT && calls == sent);
    pthread_mutex_lock(&chip), blocked = 0, pthread_cond_broadcast(&changed), pthread_mutex_unlock(&chip);
    assert(!wait_for(dev, 6, f, VK_TRUE, UINT64_MAX) && done[id[5]] && calls == sent + 1); // three uploads, one submission
    assert(!g_status(dev, g_stand.e[0].group->fence) && status(dev, f[2]) == VK_SUCCESS);
    reset(dev, 6, f);
    assert(!g_stand.n && !g_held_n);
    // A fence that somebody waits for before it is submitted, and that then is held.
    pthread_t t;
    uintptr_t none;
    pthread_create(&t, NULL, wait_early, &f[5]);
    os_sleep_ns(5000000);
    blocked = 1;
    for (int i = 0; i < 3; i++) assert(!give(1, 0, 0, f[i], &none));
    assert(!give(1, 0, 0, f[5], &none) && g_held_n == 1);
    pthread_mutex_lock(&chip), blocked = 0, pthread_cond_broadcast(&changed), pthread_mutex_unlock(&chip);
    pthread_join(t, NULL);
    // Only a fence, for all that came before; and idle takes along what is held.
    blocked = 1;
    reset(dev, 6, f);
    for (int i = 0; i < 5; i++) assert(!give(1, 0, 0, f[i], &id[i]));
    assert(!submit1(queue, 0, NULL, f[5]) && status(dev, f[5]) == VK_NOT_READY);
    pthread_mutex_lock(&chip), blocked = 0, pthread_cond_broadcast(&changed), pthread_mutex_unlock(&chip);
    assert(!idle(queue) && status(dev, f[5]) == VK_SUCCESS && done[id[4]]);
    for (int i = 0; i < 6; i++) destroy(dev, f[i], NULL);
    return unused;
}
static void *lost(void *unused) { // the driver gives up
    VkFence f[4];
    uintptr_t id;
    for (int i = 0; i < 4; i++) f[i] = make();
    blocked = 1;
    for (int i = 0; i < 4; i++) assert(!give(1, 0, 0, f[i], &id));
    fail_with = VK_ERROR_DEVICE_LOST, fail_every = 1;
    VkFence big = make();
    assert(give(30, 0, 1, big, &id) == VK_ERROR_DEVICE_LOST);
    assert(wait_for(dev, 1, &f[3], VK_TRUE, UINT64_MAX) == VK_ERROR_DEVICE_LOST && status(dev, f[3]) == VK_ERROR_DEVICE_LOST);
    pthread_mutex_lock(&chip), blocked = 0, pthread_cond_broadcast(&changed), pthread_mutex_unlock(&chip);
    assert(!wait_for(dev, 3, f, VK_TRUE, UINT64_MAX));
    return unused;
}
static void on_a_thread(void *(*fn)(void *)) {
    pthread_t t;
    pthread_create(&t, NULL, fn, NULL), pthread_join(t, NULL);
}
int main(int argc, char **argv) {
    if (argc > 1) rounds = atoi(argv[1]);
    alarm(100); // waiting forever is a failure, too
    if (!fork()) { // off
        unsetenv("BG3_MERGE_UPLOADS");
        _exit(bg3_vk_queue_function("vkQueueSubmit", (PFN_vkVoidFunction)drv_submit) == (PFN_vkVoidFunction)drv_submit ? 0 : 1);
    }
    int bad = 1;
    wait(&bad), assert(!bad);
    setenv("BG3_MERGE_UPLOADS", "1", 1);
#define GAME(to, vk, drv) to = (PFN_##vk)bg3_vk_queue_function(#vk, (PFN_vkVoidFunction)drv)
    GAME(submit1, vkQueueSubmit, drv_submit), GAME(submit2, vkQueueSubmit2, drv_submit2), GAME(wait_for, vkWaitForFences, drv_wait);
    GAME(status, vkGetFenceStatus, drv_status), GAME(reset, vkResetFences, drv_reset), GAME(destroy, vkDestroyFence, drv_destroy), GAME(idle, vkQueueWaitIdle, drv_idle);
    assert(bg3_vk_queue_function("vkCmdDraw", (PFN_vkVoidFunction)drv_idle) == (PFN_vkVoidFunction)drv_idle);
    bg3_vk_queue_device(gdpa, dev);
    pthread_t c;
    pthread_create(&c, NULL, run_chip, NULL);
    on_a_thread(not_drawing);
    for (form = 1; form <= 2; form++) {
        all_at_once(0), all_at_once(1);
        fail_with = VK_ERROR_OUT_OF_HOST_MEMORY, fail_every = 7;
        all_at_once(1);
        fail_with = 0;
    }
    g_submit = NULL; // a game that only uses the second form
    form = 2, all_at_once(1);
    g_submit = drv_submit;
    assert(!g_held_n && !g_next && !g_stand.n);
    on_a_thread(lost);
    pthread_mutex_lock(&chip), stop = 1, pthread_cond_broadcast(&changed), pthread_mutex_unlock(&chip);
    pthread_join(c, NULL);
    puts("ok");
}
