// Textures without their finest level, in an archive of their own (platform/os/small_textures.c).
// With a folder and a file: makes the real archive out of the game's.
#include "../platform/os/small_textures.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static uint32_t g_r = 7;
static uint32_t any(uint32_t n) { g_r = g_r * 1664525u + 1013904223u; return (uint32_t)((uint64_t)g_r * n >> 32); }
static void p32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static uint32_t g32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t texture(uint8_t *f, uint32_t w, uint32_t h, uint32_t levels, const char *cc, uint32_t block) { // each level filled with its number
    memset(f, 0, 148), memcpy(f, "DDS ", 4), p32(f + 4, 124), p32(f + 12, h), p32(f + 16, w), p32(f + 20, w / 4 * (h / 4) * block), p32(f + 28, levels), memcpy(f + 84, cc, 4);
    uint64_t at = 128;
    if (!memcmp(cc, "DX10", 4)) p32(f + 128, 98), p32(f + 132, 3), p32(f + 140, 1), at = 148;
    for (uint32_t i = 0; i < levels; i++) {
        const uint32_t a = w >> i ? w >> i : 1, b = h >> i ? h >> i : 1, n = (a + 3) / 4 * ((b + 3) / 4) * block;
        memset(f + at, (int)i + 1, n), at += n;
    }
    return at;
}
static void lz4(void) {
    enum { MOST = 200000 };
    uint8_t *a = malloc(MOST), *b = malloc(MOST * 2), *c = malloc(MOST);
    for (int round = 0; round < 3000; round++) {
        const uint32_t n = round < 40 ? (uint32_t)round : any(round % 50 ? 3000 : MOST), kind = any(4);
        for (uint32_t i = 0; i < n; i++) a[i] = kind == 0 ? (uint8_t)any(256) : kind == 1 ? 0 : kind == 2 ? (uint8_t)any(3) : i > 90 && any(20) ? a[i - 90] : (uint8_t)any(256);
        const uint64_t p = small_lz4_pack(a, n, b, MOST * 2);
        assert(p && small_lz4_unpack(b, p, c, n) == (int64_t)n && !memcmp(a, c, n));
        if (n) assert(small_lz4_unpack(b, p, c, n - 1) == -1);
        if (kind == 1 && n > 1000) assert(p < n / 50);
        const uint64_t room = any((uint32_t)p + 40), q = small_lz4_pack(a, n, c, room < MOST ? room : MOST); // too little room is noticed
        assert(q <= room && (!q || q == p));
        for (int k = 0; k < 5; k++) { // whatever the bytes are, nothing outside is touched (run with -fsanitize=address)
            const uint64_t cut = any((uint32_t)p + 1);
            uint8_t *own = malloc(cut + 1), *to = malloc(n + 1);
            memcpy(own, b, cut);
            if (cut) own[any((uint32_t)cut)] ^= (uint8_t)(1 + any(255));
            small_lz4_unpack(own, cut, to, n), free(own), free(to);
        }
    }
    free(a), free(b), free(c);
}
static void cut(void) {
    uint8_t *f = malloc(8 << 20), *want = malloc(8 << 20);
    static const struct { const char *cc; uint32_t block; } kind[] = {{"DXT1", 8}, {"DXT5", 16}, {"BC4U", 8}, {"BC5U", 16}, {"DX10", 16}};
    for (int k = 0; k < 5; k++) {
        const uint64_t n = texture(f, 2048, 1024, 12, kind[k].cc, kind[k].block), m = small_texture_cut(f, n);
        const uint64_t head = k == 4 ? 148 : 128;
        assert(m == n - 512 * 256 * kind[k].block && g32(f + 12) == 512 && g32(f + 16) == 1024 && g32(f + 28) == 11 && g32(f + 20) == 256 * 128 * kind[k].block);
        assert(f[head] == 2 && f[head + 256 * 128 * kind[k].block - 1] == 2 && f[head + 256 * 128 * kind[k].block] == 3 && f[m - 1] == 12);
    }
    uint64_t n = texture(f, 512, 512, 10, "DXT1", 8);
    assert(!small_texture_cut(f, n)); // too small
    n = texture(f, 1024, 1024, 1, "DXT1", 8), assert(!small_texture_cut(f, n)); // only one level
    n = texture(f, 1024, 1024, 11, "DXT1", 8), assert(!small_texture_cut(f, n - 1)); // a byte is missing
    n = texture(f, 1024, 1024, 11, "DXT1", 8), p32(f + 112, 0xfe00), memcpy(want, f, n);
    assert(!small_texture_cut(f, n) && !memcmp(f, want, n)); // a cube, and untouched
    n = texture(f, 1024, 1024, 9, "BC5U", 16), assert(small_texture_cut(f, n)); // without its two smallest levels
    free(f), free(want);
}
static void entry(uint8_t *e, const char *name, uint64_t at, int part, int how, uint32_t size, uint32_t full) {
    memset(e, 0, 272), strcpy((char *)e, name), memcpy(e + 256, &at, 6), e[262] = (uint8_t)part, e[263] = (uint8_t)how, p32(e + 264, size), p32(e + 268, full);
}
static void archive(const char *folder) { // a small one in two parts, and back
    char name[600], out[600];
    uint8_t list[4 * 272], head[40] = {0}, two[8], *f = malloc(8 << 20), *p = malloc(8 << 20), *g = malloc(8 << 20);
    snprintf(name, sizeof name, "%s/Textures.pak", folder);
    FILE *a = fopen(name, "wb");
    snprintf(name, sizeof name, "%s/Textures_1.pak", folder);
    FILE *b = fopen(name, "wb");
    assert(a && b);
    fwrite(head, 1, 40, a);
    uint64_t n = texture(f, 1024, 1024, 11, "DXT5", 16), m = small_lz4_pack(f, n, p, 8 << 20);
    entry(list, "a/one.DDS", 40, 0, 0x42, (uint32_t)m, (uint32_t)n), fwrite(p, 1, m, a);
    n = texture(f, 256, 256, 9, "DXT5", 16);
    uint64_t k = small_lz4_pack(f, n, p, 8 << 20);
    entry(list + 272, "a/small.dds", 40 + m, 0, 0x42, (uint32_t)k, (uint32_t)n), fwrite(p, 1, k, a);
    n = texture(f, 2048, 2048, 12, "DX10", 16);
    for (uint64_t i = 148; i < n; i++) f[i] = (uint8_t)any(256); // can't be packed
    const uint64_t q = small_lz4_pack(f, n, p, 8 << 20);
    entry(list + 544, "b/two.dds", 0, 1, 0x42, (uint32_t)q, (uint32_t)n), fwrite(p, 1, q, b);
    entry(list + 816, "b/other.txt", 0, 1, 0x42, (uint32_t)q, (uint32_t)n);
    const uint64_t at = 40 + m + k, l = small_lz4_pack(list, sizeof list, p, 8 << 20);
    p32(two, 4), p32(two + 4, (uint32_t)l), fwrite(two, 1, 8, a), fwrite(p, 1, l, a);
    memcpy(head, "LSPK", 4), p32(head + 4, 18), memcpy(head + 8, &at, 8), p32(head + 16, (uint32_t)l + 8), fseek(a, 0, SEEK_SET), fwrite(head, 1, 40, a);
    fclose(a), fclose(b);
    snprintf(out, sizeof out, "%s/small.pak", folder);
    SmallTextures now;
    for (int threads = 1; threads <= 3; threads++) {
        assert(small_textures_make(folder, out, threads, &now, NULL) && now.done == now.files);
        a = fopen(out, "rb");
        assert(a && fread(head, 1, 40, a) == 40 && !memcmp(head, "LSPK", 4) && head[20] == 2 && head[21] == 1);
        uint64_t to;
        memcpy(&to, head + 8, 8);
        assert(!fseek(a, (long)to, SEEK_SET) && fread(two, 1, 8, a) == 8 && g32(two) == 2 && fread(p, 1, g32(two + 4), a) == g32(two + 4));
        assert(small_lz4_unpack(p, g32(two + 4), list, sizeof list) == 544);
        for (int i = 0; i < 2; i++) {
            const uint8_t *e = list + i * 272;
            const int first = !strcmp((const char *)e, "a/one.DDS");
            uint64_t place = 0;
            memcpy(&place, e + 256, 6);
            assert(place % 64 == 0 && !fseek(a, (long)place, SEEK_SET) && fread(p, 1, g32(e + 264), a) == g32(e + 264));
            if (first) assert(e[263] == 0x12 && small_lz4_unpack(p, g32(e + 264), g, 8 << 20) == (int64_t)g32(e + 268) && g[128] == 2 && g32(g + 12) == 512);
            else assert(!strcmp((const char *)e, "b/two.dds") && !e[263] && !g32(e + 268) && g32(p + 12) == 1024 && !memcmp(p + 148, f + 148 + 2048 * 2048, g32(e + 264) - 148));
        }
        fclose(a);
    }
    const int stop = 1;
    assert(!small_textures_make(folder, out, 2, &now, &stop) && !small_textures_make("/nowhere", out, 2, &now, NULL));
    remove(out), snprintf(name, sizeof name, "%s/Textures.pak", folder), remove(name), snprintf(name, sizeof name, "%s/Textures_1.pak", folder), remove(name);
    free(f), free(p), free(g);
}
int main(int argc, char **argv) {
    if (argc > 2) {
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        const int ok = small_textures_make(argv[1], argv[2], argc > 3 ? atoi(argv[3]) : 3, NULL, NULL);
        clock_gettime(CLOCK_MONOTONIC, &b);
        printf("%s, %.1f s\n", ok ? "made" : "failed", (double)(b.tv_sec - a.tv_sec) + (double)(b.tv_nsec - a.tv_nsec) / 1e9);
        return !ok;
    }
    char folder[] = "/tmp/small_textures.XXXXXX";
    assert(mkdtemp(folder));
    lz4(), cut(), archive(folder), remove(folder);
    puts("small_textures_test: ok");
}
