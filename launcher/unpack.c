// See unpack.h.
#include "unpack.h"
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "lzma/LzmaDec.h"
size_t ZSTD_decompress(void *to, size_t room, const void *from, size_t n); // zstd/zstddeclib.c, which has no header of its own

static void *lzma_alloc(ISzAllocPtr p, size_t n) { (void)p; return malloc(n); }
static void lzma_free(ISzAllocPtr p, void *m) { (void)p; free(m); }
static const ISzAlloc g_lzma = {lzma_alloc, lzma_free};
static uint32_t u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
// Where the first file's bytes begin, and how they are packed; 0: no zip we can read
static size_t zip_start(const uint8_t *p, size_t n, int *how) {
    if (n < 30 || memcmp(p, "PK\3\4", 4) || (p[6] & 1)) return 0;
    const size_t at = 30 + (size_t)(p[26] | p[27] << 8) + (size_t)(p[28] | p[29] << 8);
    *how = p[8] | p[9] << 8;
    return at < n && *how == 8 ? at : 0;
}
bool unzip_first(const uint8_t *p, size_t n, size_t most, Bytes *out) {
    int how;
    const size_t at = zip_start(p, n, &how);
    z_stream z = {.next_in = (Bytef *)(uintptr_t)(p + at), .avail_in = (uInt)(n - at)};
    if (!at || inflateInit2(&z, -15) != Z_OK) return false;
    static const size_t STEP = 1 << 18;
    uint8_t *t = malloc(STEP);
    int r = t ? Z_OK : Z_MEM_ERROR;
    while (r == Z_OK) {
        z.next_out = t, z.avail_out = (uInt)STEP;
        r = inflate(&z, Z_NO_FLUSH);
        const size_t got = STEP - z.avail_out;
        if ((r != Z_OK && r != Z_STREAM_END) || got > most - out->len) { r = Z_DATA_ERROR; break; }
        bytes_add(out, t, got);
        if (out->failed) r = Z_MEM_ERROR;
    }
    free(t), inflateEnd(&z);
    return r == Z_STREAM_END;
}
bool unpack_piece(const uint8_t *p, size_t n, uint8_t *out, size_t size) {
    if (n > 23 && !memcmp(p, "VSZa", 4)) // 4 bytes checksum, the data, 4 bytes checksum, 8 bytes size, "zsv"
        return !memcmp(p + n - 3, "zsv", 3) && ZSTD_decompress(out, size, p + 8, n - 8 - 15) == size;
    if (n > 22 && !memcmp(p, "VZa", 3)) { // 4 bytes checksum, 5 of LZMA's settings, the data, 4 bytes checksum, 4 bytes size, "zv"
        if (memcmp(p + n - 2, "zv", 2) || u32(p + n - 6) != size) return false;
        SizeT made = size, used = n - 12 - 10;
        ELzmaStatus how;
        return LzmaDecode(out, &made, p + 12, &used, p + 7, 5, LZMA_FINISH_ANY, &how, &g_lzma) == SZ_OK && made == size;
    }
    int how;
    const size_t at = zip_start(p, n, &how);
    z_stream z = {.next_in = (Bytef *)(uintptr_t)(p + at), .avail_in = (uInt)(n - at), .next_out = out, .avail_out = (uInt)size};
    if (!at || inflateInit2(&z, -15) != Z_OK) return false;
    const bool ok = inflate(&z, Z_FINISH) == Z_STREAM_END && !z.avail_out;
    inflateEnd(&z);
    return ok;
}
