// Reads files from many threads through the cache, and compares with what they hold.
#include "../platform/os/archive_cache.h"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The "files": every byte follows from its place. The last read of each kind isn't a whole number of blocks.
static const struct { const char *path; int64_t size; } file[] = {
    {"/x/VirtualTextures_1.pak", (300ll << 20) + 12345}, {"/x/Shared.pak", (40ll << 20) + 777}, {"/x/Small.pak", 100}};
static uint8_t byte_at(int f, int64_t at) { return (uint8_t)((at >> 3) * 2654435761u >> 13 ^ at ^ f * 77); }
static atomic_ullong reads, broken;
static ssize_t from(void *p, void *buf, size_t n, int64_t off) {
    int f = (int)(intptr_t)p;
    if (off < 0) return -1;
    if (off >= file[f].size) return 0;
    if ((int64_t)n > file[f].size - off) n = (size_t)(file[f].size - off);
    for (size_t i = 0; i < n; i++) ((uint8_t *)buf)[i] = byte_at(f, off + (int64_t)i);
    if (++reads % 97 == 0) { // now and again the card fails: the caller may see that, but never wrong data
        memset(buf, 0xee, n);
        broken++;
        return -1;
    }
    return (ssize_t)n;
}
static void *reader(void *seed) {
    unsigned r = (unsigned)(intptr_t)seed;
    uint8_t *buf = malloc(3 << 20);
    for (int i = 0; i < 1200; i++) {
        int f = rand_r(&r) % 3;
        int id = archive_id(file[f].path);
        size_t n = f == 0 ? (rand_r(&r) % 4 ? 65536 : 1 + rand_r(&r) % (2 << 20)) : 1 + (size_t)rand_r(&r) % (rand_r(&r) % 8 ? 9000 : 300000);
        int64_t off = ((int64_t)rand_r(&r) << 16 ^ rand_r(&r)) % (file[f].size + 50);
        if (f == 0 && rand_r(&r) % 3) off = off % (100 << 20) & ~65535ll;
        ssize_t got = archive_read(id, file[f].size, from, (void *)(intptr_t)f, buf, n, off);
        int64_t left = file[f].size - off, want = left <= 0 ? 0 : left < (int64_t)n ? left : (int64_t)n;
        assert(got <= want);
        assert(got == want || broken);
        for (ssize_t k = 0; k < got; k++) assert(buf[k] == byte_at(f, off + k));
    }
    free(buf);
    return NULL;
}
int main(void) {
    assert(archive_id("/x/thing.txt") == -1 && archive_id("pak") == -1);
    assert(archive_id(file[0].path) == archive_id(file[0].path) && archive_id(file[0].path) != archive_id(file[1].path));
    { // one after the other in steps of 64 KB, as large textures are read: few reads from the file. A single small one: only its part
        const int id = archive_id(file[1].path);
        static uint8_t buf[65536];
        setenv("BG3_FREE_MB", "6000", 1);
        for (int64_t off = 0; off < 10 << 20; off += (int64_t)sizeof buf) {
            assert(archive_read(id, file[1].size, from, (void *)1, buf, sizeof buf, off) == (ssize_t)sizeof buf);
            for (size_t k = 0; k < sizeof buf; k++) assert(buf[k] == byte_at(1, off + (int64_t)k));
        }
        assert(reads == 12 && archive_bytes_read() == 10 << 20);
        assert(archive_read(id, file[1].size, from, (void *)1, buf, 5000, (20 << 20) + (300 << 10)) == 5000);
        assert(reads == 13 && archive_bytes_read() == (10 << 20) + (128 << 10));
        // up to the file's end
        for (int64_t off = 39 << 20; off < file[1].size; off += (int64_t)sizeof buf) {
            const int64_t want = file[1].size - off < (int64_t)sizeof buf ? file[1].size - off : (int64_t)sizeof buf;
            assert(archive_read(id, file[1].size, from, (void *)1, buf, sizeof buf, off) == want);
            for (int64_t k = 0; k < want; k++) assert(buf[k] == byte_at(1, off + k));
        }
    }
    const char *left[] = {"6000", "300", "500"}; // MiB of free memory: it grows, shrinks, stays
    for (int round = 0; round < 3; round++) {
        setenv("BG3_FREE_MB", left[round], 1);
        pthread_t t[8];
        for (intptr_t i = 0; i < 8; i++) pthread_create(&t[i], NULL, reader, (void *)(i + 1 + round * 8));
        for (int i = 0; i < 8; i++) pthread_join(t[i], NULL);
        char text[256];
        archive_report(text, sizeof text);
        printf("%s\n", text);
    }
    puts("archive_cache_test: ok");
}
