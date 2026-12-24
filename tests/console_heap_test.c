// The memory requests of a real session, given to the console's own allocator (libounce's malloc.o, made loadable by
// tools/test_platform.sh) with the console's 8992 MiB. The game's first start failed at the first of them.
#include <fcntl.h>
#include <libkern/OSCacheControl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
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
#include "../platform/os/blocks.c"
#undef malloc
#undef free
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

int main(int argc, char **argv) {
    int fd = argc > 1 ? open(argv[1], O_RDONLY) : -1;
    enum { TEXT = 0x20000, ALL = 0x50000 };
    uint8_t *p = mmap((void *)0x700000000, ALL, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
    char *heap = mmap((void *)0x800000000, 8992ull << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE | MAP_FIXED, -1, 0);
    if (fd < 0 || p == MAP_FAILED || heap == MAP_FAILED || read(fd, p, ALL) <= TEXT || mprotect(p, TEXT, PROT_READ | PROT_EXEC)) return perror("loading"), FAIL;
    sys_icache_invalidate(p, TEXT);
    R = (void *)p;
    R->start(put, heap, 8992ull << 20);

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
    size_t cost = before - R->unused();
    printf("ok; %zu MiB for requests of %zu MiB, %llu MiB still free\n", cost >> 20, sum >> 20, R->unused() >> 20);
    return cost < sum * 112 / 100 ? 0 : FAIL;
}
