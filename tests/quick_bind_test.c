// Looking up index buffers without the lock (vk_index.c), while another thread makes and destroys buffers all the time: what the
// readers look for has to be found, and what was never made must not be. And that BG3_QUICK_BIND and BG3_AB switch it.
#include "../runtime/src/vk_index.c"
#include "../runtime/src/index_order.c"
#include "../runtime/src/order_cache.c"
#include "../runtime/src/shadow_model.c"
#undef NDEBUG
#include <assert.h>

static int g_ab_off;
static uint64_t g_fetched;
void bg3_depth_fetch(uint64_t model) { g_fetched = model; }
int bg3_ab_off(const char *name) { return !strcmp(name, "bind") && g_ab_off; }
VkResult bg3_vk_alloc_for_models(VkDevice dev, const VkMemoryAllocateInfo *info, VkDeviceMemory *out) {
    (void)dev, (void)info, (void)out;
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

enum { STAYS = 6000, COMES = 6000, READERS = 4 };
static VkBuffer handle(uint64_t n) { return (VkBuffer)(uintptr_t)(0x100000 + n * 0x40); }
static const VkBufferCreateInfo g_info = {.usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT, .size = 6000};
static volatile int g_over;
// In the order of the last frame (BG3_BIND_AHEAD): the same things again and again, now and then one more or less, with some that come and go between.
static void *follows(void *which) {
    const int order = 1 + (int)(uintptr_t)which % 2;
    uint32_t r = 7 + (uint32_t)(uintptr_t)which;
    while (!g_over) {
        IndexState s = {0};
        bg3_vk_index_pass(&s, order); // two threads to a pass: sometimes one has it, sometimes the other
        __atomic_fetch_add(&g_frame, 1, __ATOMIC_RELAXED);
        for (uint64_t i = 0; i < 900; i++) {
            r = r * 1664525 + 1013904223;
            if ((r >> 8) % 100 == 0) continue;
            const uint64_t n = i % 5 == 4 ? STAYS + i : i * 13 % STAYS;
            bg3_vk_index_bind(&s, handle(n), 0, VK_INDEX_TYPE_UINT16);
            if (n < STAYS) assert(s.of && s.of->buffer == (uint64_t)handle(n));
            if (s.first) bg3_vk_index_drawn(&s, n);
        }
    }
    return NULL;
}
static uint64_t g_found[READERS], g_with_lock[READERS];
static void *reads(void *which) {
    const uintptr_t me = (uintptr_t)which;
    for (uint32_t i = (uint32_t)me * 977; !g_over; i++) {
        const uint64_t n = i * 7919u % STAYS;
        Indices *x = NULL;
        if (!find_without_lock((uint64_t)handle(n), &x)) g_with_lock[me]++;
        else assert(x && x->buffer == (uint64_t)handle(n) && x->size == 6000), g_found[me]++;
        if (find_without_lock((uint64_t)handle(STAYS + COMES + n), &x)) assert(!x);
        IndexState s = {0}; // the way the game takes: always right
        bg3_vk_index_bind(&s, handle(n), 0, VK_INDEX_TYPE_UINT16);
        assert(s.of && s.of->buffer == (uint64_t)handle(n) && s.bytes == 2);
        bg3_vk_index_bind(&s, handle(STAYS + COMES + n), 0, VK_INDEX_TYPE_UINT32);
        assert(!s.of && s.bytes == 4);
    }
    return NULL;
}

// The boxes around the parts of a model: each triangle has to be in one of them, whatever the model is like
static void parts(void) {
    enum { N = 3000 };
    static uint32_t index[N * 3];
    static float p[N * 3][3];
    for (int shape = 0; shape < 4; shape++) {
        const uint32_t n = shape == 3 ? 5 : N;
        for (uint32_t t = 0; t < n; t++)
            for (uint32_t c = 0; c < 3; c++) {
                const float a = (float)t / (float)n * 5, wide = (float)(rand() % 100) * .002f;
                float *v = p[t * 3 + c];
                index[t * 3 + c] = t * 3 + c;
                if (shape == 0) v[0] = cosf(a) * 7 + wide, v[1] = sinf(a) * 7 - wide, v[2] = a; // bent and long
                else if (shape == 1) v[0] = (float)(rand() % 1000), v[1] = -5, v[2] = (float)(rand() % 1000) - 2000; // flat
                else if (shape == 2) v[0] = v[1] = v[2] = 3; // a point
                else v[0] = (float)rand(), v[1] = (float)-rand(), v[2] = 1e-9f * (float)c;
            }
        ModelBox b;
        divide(index, n, (const float(*)[3])p, &b);
        assert(b.parts >= 1 && b.parts <= MODEL_PARTS && (shape || b.parts == MODEL_PARTS) && (shape != 2 || b.parts == 1));
        double all = 1, sum = 0;
        for (int k = 0; k < 3; k++) all *= (double)(b.high[k] - b.low[k]);
        for (int i = 0; i < b.parts; i++) {
            double one = 1;
            for (int k = 0; k < 3; k++) one *= (double)(b.high[k] - b.low[k]) * (b.part[i][3 + k] - b.part[i][k]) / 255;
            sum += one;
        }
        assert(shape || sum < all / 4); // much less empty space
        for (uint32_t t = 0; t < n; t++) {
            int in_one = 0;
            for (int i = 0; i < b.parts; i++) {
                int in = 1;
                for (uint32_t c = 0; c < 3; c++)
                    for (int k = 0; k < 3; k++) {
                        const float size = b.high[k] - b.low[k], v = p[index[t * 3 + c]][k], a_little = size * 1e-5f + 1e-12f;
                        in &= v >= b.low[k] + size * b.part[i][k] / 255 - a_little && v <= b.low[k] + size * b.part[i][3 + k] / 255 + a_little;
                    }
                in_one |= in;
            }
            assert(in_one);
        }
    }
}
int main(void) {
    setenv("BG3_INDEX_STATS", "1", 1);
    parts();
    assert(!g_quick);
    setenv("BG3_QUICK_BIND", "1", 1), g_ab_off = 1, bg3_vk_index_frame(), assert(!g_quick);
    IndexState s = {0};
    for (uint64_t i = 0; i < STAYS; i++) bg3_vk_index_made(handle(i), &g_info);
    bg3_vk_index_bind(&s, handle(5), 0, VK_INDEX_TYPE_UINT16), assert(s.of && s.of->buffer == (uint64_t)handle(5));
    g_ab_off = 0, bg3_vk_index_frame(), assert(g_quick);
    bg3_vk_index_bind(&s, handle(6), 0, VK_INDEX_TYPE_UINT16), assert(s.of && s.of->buffer == (uint64_t)handle(6));
    bg3_vk_index_bind(&s, handle(6), 4, VK_INDEX_TYPE_UINT16), assert(!s.of); // from its middle: not ours to touch

    // Something is changing: it goes by the lock.
    Indices *x = NULL;
    change_begins(), assert(!find_without_lock((uint64_t)handle(5), &x));
    change_ends(), assert(find_without_lock((uint64_t)handle(5), &x) && x);
    // A search that was led in a circle ends.
    Indices *one = x, *next = one->next;
    uint64_t other = STAYS;
    while (hash_of((uint64_t)handle(other)) % BUCKETS != hash_of((uint64_t)handle(5)) % BUCKETS) other++;
    one->next = one, assert(!find_without_lock((uint64_t)handle(other), &x)), one->next = next;
    assert(find_without_lock((uint64_t)handle(other), &x) && !x);

    // What came after what: guessed right from the second time on, and corrected where it isn't.
    IndexState f = {0};
    bg3_vk_index_pass(&f, 1), assert(!f.order); // not asked for
    g_ahead = 1, assert(stats_on());
    for (int turn = 0; turn < 5; turn++) {
        g_followed = g_not_followed = 0, g_frame++, bg3_vk_index_pass(&f, 1 + turn / 4), assert(f.order == 1 + turn / 4);
        IndexState second = {0};
        bg3_vk_index_pass(&second, 1 + turn / 4), assert(!second.order); // one more in the same frame has none
        for (uint64_t i = 0; i < 50; i++) {
            if (turn == 3 && i == 30) continue;
            const uint64_t n = turn == 2 && i == 20 ? 999 : i % 10 == 7 ? 21 : i * 3; // some several times
            g_fetched = 0;
            bg3_vk_index_bind(&f, handle(n), 0, VK_INDEX_TYPE_UINT16), assert(f.of && f.of->buffer == (uint64_t)handle(n));
            if (turn == 1) assert(g_fetched == (i < 48 ? 1000 + ((i + 2) % 10 == 7 ? 21 : (i + 2) * 3) : 0));
            assert(f.first), bg3_vk_index_drawn(&f, 1000 + n), bg3_vk_index_drawn(&f, 5); // of two draws with the same buffer the first counts
        }
        // The second time all is as expected; then one is new; then that one is gone again, and another; the other pass has an order of its own.
        static const uint64_t right[5] = {0, 50, 49, 48, 0};
        if (g_followed != right[turn]) printf("turn %d: %d\n", turn, (int)g_followed);
        assert(g_followed == right[turn]);
    }
    g_frame++, bg3_vk_index_pass(&f, 1), bg3_vk_index_bind(&f, handle(3), 0, VK_INDEX_TYPE_UINT16), bg3_vk_index_gone(handle(6)), bg3_vk_index_bind(&f, handle(6), 0, VK_INDEX_TYPE_UINT16);
    assert(!f.of), bg3_vk_index_made(handle(6), &g_info);

    pthread_t t[READERS], u[READERS];
    for (uintptr_t i = 0; i < READERS; i++) assert(!pthread_create(&u[i], NULL, follows, (void *)i));
    for (uintptr_t i = 0; i < READERS; i++) assert(!pthread_create(&t[i], NULL, reads, (void *)i));
    const uint64_t end = os_monotonic_ns() + 2000000000ull;
    uint64_t turns = 0;
    for (; os_monotonic_ns() < end; turns++) {
        for (uint64_t i = 0; i < COMES; i++) bg3_vk_index_made(handle(STAYS + i), &g_info);
        for (uint64_t i = 0; i < COMES; i++) bg3_vk_index_gone(handle(STAYS + i * 7 % COMES));
    }
    g_over = 1;
    for (int i = 0; i < READERS; i++) assert(!pthread_join(u[i], NULL));
    uint64_t found = 0, again = 0;
    for (int i = 0; i < READERS; i++) assert(!pthread_join(t[i], NULL)), found += g_found[i], again += g_with_lock[i];
    assert(turns && found > 1000 && !(g_changes & 1));
    for (uint64_t i = 0; i < STAYS; i++) assert(find((uint64_t)handle(i)));
    for (uint64_t i = 0; i < COMES; i++) assert(!find((uint64_t)handle(STAYS + i)));
    fprintf(stderr, "%llu found without the lock while %llu buffers came and went, %llu times something was changing\n", (unsigned long long)found, (unsigned long long)turns * COMES, (unsigned long long)again);
    puts("ok");
}
