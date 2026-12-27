// The memory requests of a real session, given to the console's own allocator (libounce's malloc.o, made loadable by
// tools/test_platform.sh) with the console's 8992 MiB. The game's first start failed at the first of them.
#include <fcntl.h>
#include <libkern/OSCacheControl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static struct {
    void (*start)(void (*)(const char *), char *, size_t);
    void *(*malloc)(size_t);
    void (*free)(void *);
    void *(*memalign)(size_t, size_t);
    uint64_t (*unused)(void);
} *R;
#define malloc(n) R->malloc(n)
#define free(p) console_free(p)
static void console_free(void *p);
void os_log_now(void) {}
#include "../platform/os/blocks.c"
#undef malloc
#undef free
#define __real_malloc(n) R->malloc(n)
#define __real_free(p) console_free(p)
#define __real_calloc(n, size) R->malloc((n) * (size)) // as good for this
#define __real_memalign(align, size) R->memalign(align, size)
#define __real_heapGetFreeSize() ((size_t)R->unused())
#define __real_realloc(p, n) ((void)(n), (void *)NULL) // not tested with others' memory
static struct { void *at; size_t size; } g_known[4]; // the console's own malloc_usable_size isn't among the exported ones
static size_t known_size(void *p) {
    for (int i = 0; i < 4; i++) if (p && g_known[i].at == p) return g_known[i].size;
    return 0;
}
#define __real_malloc_usable_size(p) known_size(p)
#include "../platform/switch2/big_malloc.c"
static void console_free(void *p) { // the map of a region comes from calloc, which is this Mac's
    if ((uintptr_t)p >= 0x800000000 && (uintptr_t)p < 0x800000000 + (8992ull << 20)) R->free(p);
    else free(p);
}

// Every request over 1 MiB from the start to walking around in the first level, in KiB. The smaller ones come to 389 MiB.
static const int asked[] = {
    16388, 32768, 2052, 237568, 147456, 32768, 45056, 32768, 32768, 65536, 45056, 13972, 32768, 2052, 2052, 2052, 2052,
    2052, 2052, 2052, 2052, 32768, 2052, 32768, 32768, 32768, 2052, 32768, 65536, 65536, 2052, 2052, 2052, 65536, 2052,
    2052, 2052, 2052, 65536, 65536, 69632, 65536, 65536, 131072, 2052, 2052, 1176, 2052, 5940, 9924, 131072, 2052, 2052,
    2052, 2052, 2052, 2052, 131072, 2052, 8196, 8196, 8196, 8196, 8196, 131072, 5648, 1260, 1288, 1196, 1096, 1036, 1264,
    1072, 1084, 1148, 1384, 1368, 1040, 1444, 131072, 1936, 1416, 1304, 1064, 1200, 2104, 1536, 131072, 3440, 1680, 3448,
    131072, 2700, 3392, 3556, 2000, 1912, 2200, 1040, 1800, 1252, 1036, 1040, 2140, 1124, 1036, 1856, 2008, 1300, 2236,
    1048, 1032, 1044, 1040, 131072, 262144, 8196, 2052, 2052, 6588, 6588, 262144, 262144, 69632};
enum { ASKED = sizeof asked / sizeof *asked, SMALL = 98, FAIL = 1 }; // SMALL: chunks of pages.c for the smaller ones
#define CHECK(x) do { if (!(x)) { printf("failed: %s, with %llu MiB free\n", #x, R->unused() >> 20); return FAIL; } } while (0)
static void put(const char *s) { fputs(s, stderr); }

// Act 3 as far as its log goes, in turns: the game's memory in pieces, graphics memory, the rest in small requests.
// The driver takes a plain malloc of 64 KiB more than it needs, and 16 MiB for whatever is small (native_owner_take_room in
// libouncevk.a). It also takes chunks of 4 MiB + 64 KiB (native_chunk_allocate): 195 of them already in the menu, and with only requests of
// 16 MiB served from the region they used up what was left outside (logs 38 and 39). What is left has to do for more blocks of 64 MiB, which is what the game asks for.
enum How { PLAIN, REGIONS, ONE };
static int act3(enum How how) {
    enum { PIECES = 2260, LARGE_ONES = 33, SEGMENTS = 30, CHUNKS = 215, SMALLS = 1000, MOST = LARGE_ONES + SEGMENTS };
    static const uint8_t large[] = {32, 32, 88, 64, 64, 64, 64, 64, 64, 64, 64}; // MiB, and one image of 399
    static struct { uint8_t *at; size_t size; } g[MOST];
    static void *piece[PIECES];
    if (how == ONE) CHECK(!blocks_reserve(((R->unused() - ((size_t)BLOCKS_LEFT_MB << 20)) & ~(size_t)0x1ffffff) - 0x20000));
    CHECK(blocks_alloc(126 << 20, 2 << 20) && blocks_alloc(296 << 20, 2 << 20));
#define TAKE(size) (how == PLAIN ? R->malloc(size) : __wrap_malloc(size))
    for (int i = 0; i < 160; i++) CHECK(TAKE(1 << 20)); // archive_cache.c
    const size_t outside = R->unused();
    for (int i = 0; i < 195; i++) CHECK(TAKE((4 << 20) + 0x10000)); // before most of the game's own
    if (how == ONE) CHECK(R->unused() == outside); // all of it from the region
    for (int i = 0, s = 0, k = 0, c = 195; i < PIECES; i++) {
        for (; c * PIECES < i * CHUNKS; c++) CHECK(TAKE((4 << 20) + 0x10000));
        CHECK(piece[i] = blocks_alloc(2 << 20, 2 << 20));
        if (i % 7 == 3) blocks_free(piece[i - 2], 2 << 20), piece[i - 2] = blocks_alloc(2 << 20, 2 << 20);
        for (; s * PIECES < i * MOST; s++) {
            g[s].size = ((s % 2 || s / 2 >= LARGE_ONES ? 16 : s == 8 ? 399 : s < 24 ? large[s / 2 % 11] : 32) << 20) + (size_t)0x10000;
            CHECK(g[s].at = TAKE(g[s].size));
            g[s].at[0] = g[s].at[g[s].size - 1] = (uint8_t)s;
        }
        for (; k * PIECES < i * SMALLS; k++) CHECK(R->malloc((size_t)(k * 37 % 500 + 1) << 10));
    }
    for (int s = 0; s < MOST; s++) CHECK(!g[s].at || (g[s].at[0] == (uint8_t)s && g[s].at[g[s].size - 1] == (uint8_t)s));
    const size_t left = R->unused() + (how == PLAIN ? 0 : blocks_unused()), block = (64 << 20) + 0x10000;
    static void *extra[BIG_COUNT];
    int more = 0;
    while (more < BIG_COUNT && (extra[more] = TAKE(block))) more++;
    printf("%d more blocks of 64 MiB in the last %zu MiB\n", more, left >> 20);
    if (how != ONE) return 0; // for comparison only
    CHECK(more >= 3);
    for (int i = 0; i < more; i++) __wrap_free(extra[i]);
    CHECK(__wrap_malloc_usable_size(g[1].at) == g[1].size && !__wrap_malloc_usable_size(g[1].at + 0x10000));
    CHECK(g[1].at = __wrap_realloc(g[1].at, 20 << 20));
    CHECK(g[1].at[0] == 1);
    g[1].size = 20 << 20;
    const size_t before = blocks_unused();
    for (int s = 0; s < MOST; s++) if (g[s].at) __wrap_free(g[s].at);
    enum { STAY = 160 + CHUNKS }; // the archives and the driver's chunks
    CHECK(g_bigs == STAY && g_big_sum == ((size_t)160 << 20) + CHUNKS * (((size_t)4 << 20) + 0x10000) && blocks_unused() > before);
    for (int s = 0; s < MOST; s++) if (g[s].at) CHECK(g[s].at = __wrap_malloc(g[s].size)); // the room is usable again
    // Counting: what was asked for is in the list, and what was given back isn't. The sizes are known afterwards only, so by hand.
    char text[700];
    void *own = R->malloc(5 << 20), *other = R->malloc(100 << 10), *big = __wrap_calloc(1 << 10, 17 << 10);
    CHECK(own && other && big && !((uint8_t *)big)[(17 << 20) - 1] && g_bigs == STAY + MOST + 1);
    g_known[0].at = own, g_known[0].size = 5 << 20, g_known[1].at = other, g_known[1].size = 100 << 10;
    count(own, (void *)act3, 1), count(other, (void *)act3, 1);
    CHECK(g_class_bytes[5] == 5 << 20 && g_class_count[3] == 1);
    switch2_heap_report(text, sizeof text);
    CHECK(strstr(text, ": 5 MiB in 2,"));
    __wrap_free(own), __wrap_free(other), __wrap_free(big);
    // With the console's heap used up small requests still get something.
    void *last = NULL, *small = NULL;
    while ((small = R->malloc(512 << 10))) *(void **)small = last, last = small;
    static const size_t less[] = {8 << 10, 8000, 5000, 3000, 2048};
    for (int i = 0; i < 5; i++) while ((small = R->malloc(less[i]))) *(void **)small = last, last = small;
    CHECK((small = __wrap_malloc(8 << 10)) && __wrap_malloc_usable_size(small) == 8 << 10);
    __wrap_free(small);
    CHECK((small = __wrap__malloc_r(NULL, 3000)) && __wrap_malloc_usable_size(small) == 3000 && g_bigs == STAY + MOST + 1); // the C library's, too
    memset(small, 7, 3000);
    CHECK((small = __wrap__realloc_r(NULL, small, 5000)) && ((char *)small)[2999] == 7);
    __wrap__free_r(NULL, small);
    CHECK((small = __wrap__calloc_r(NULL, 10, 800)) && !((char *)small)[7999]);
    __wrap__free_r(NULL, small);
    CHECK((small = __wrap__memalign_r(NULL, 64, 2048)));
    __wrap__free_r(NULL, small);
    while (last) small = *(void **)last, R->free(last), last = small;
    CHECK(!g_class_bytes[5] && !g_class_count[5] && !g_class_bytes[3] && !g_class_count[3] && g_bigs == STAY + MOST);
    switch2_heap_report(text, sizeof text);
    CHECK(!strstr(text, "MiB in 2,"));
    printf("ok; Act 3 fits, with %d more blocks of 64 MiB in the last %zu MiB\n", more, left >> 20);
    return 0;
}

int main(int argc, char **argv) {
    int fd = argc > 1 ? open(argv[1], O_RDONLY) : -1;
    enum { TEXT = 0x20000, ALL = 0x50000 };
    uint8_t *p = mmap((void *)0x700000000, ALL, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
    char *heap = mmap((void *)0x800000000, 8992ull << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE | MAP_FIXED, -1, 0);
    if (fd < 0 || p == MAP_FAILED || heap == MAP_FAILED || read(fd, p, ALL) <= TEXT || mprotect(p, TEXT, PROT_READ | PROT_EXEC)) return perror("loading"), FAIL;
    sys_icache_invalidate(p, TEXT);
    R = (void *)p;
    R->start(put, heap, 8992ull << 20);

    if (argc > 2) return act3(!strcmp(argv[2], "plain") ? PLAIN : !strcmp(argv[2], "regions") ? REGIONS : ONE);
    size_t before = R->unused(), sum = 0;
    CHECK(!R->memalign(2 << 20, 126 << 20)); // why blocks.c exists. If this works one day, it may be superfluous
    CHECK(blocks_alloc(126 << 20, 2 << 20)); // the game's image
    CHECK(blocks_alloc(296 << 20, 2 << 20)); // its translated code
    sum += (size_t)(126 + 296) << 20;
    for (int i = 0, small = 0; i < ASKED; i++) {
        for (; small * ASKED < i * SMALL; small++, sum += 4 << 20) CHECK(blocks_alloc(4 << 20, 0x1000));
        size_t size = (size_t)asked[i] << 10, align = size >= 32 << 20 ? 32 << 20 : 0x1000;
        void *at = blocks_alloc(size, align);
        CHECK(at && (uintptr_t)at % align == 0);
        sum += size;
    }
    size_t cost = before - R->unused(), room = 0;
    for (int i = 0; i < g_count; i++) room += g_region[i].unused * BLOCKS_STEP; // still to be had
    printf("ok; %zu MiB for requests of %zu MiB, of which %zu MiB still have room, %llu MiB still free\n", cost >> 20, sum >> 20, room >> 20, R->unused() >> 20);
    return cost - room < sum * 101 / 100 && room < BLOCKS_REGION ? 0 : FAIL;
}
