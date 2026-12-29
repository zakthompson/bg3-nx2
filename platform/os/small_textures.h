#pragma once
#include <stdint.h>
// Makes an archive with the game's large textures without their finest level; see small_textures.c.
typedef struct {
    uint32_t files, done;           // textures that get smaller; how many of them are there
    uint64_t read, written, before; // bytes; before: what the same textures take in the game's archive
} SmallTextures;
// `data` is the game's Data folder, `out` the archive to make. Returns 1 if all went well, 0 if not or when *stop became 1; then there is
// no file at `out`. `now` is filled in while it works, for another thread to look at.
int small_textures_make(const char *data, const char *out, int threads, SmallTextures *now, const int *stop);

// The parts, for the test.
int64_t small_lz4_unpack(const uint8_t *in, uint64_t n, uint8_t *out, uint64_t room);  // the size, -1: not valid
uint64_t small_lz4_pack(const uint8_t *in, uint64_t n, uint8_t *out, uint64_t room);   // the size, 0: doesn't fit
uint64_t small_texture_cut(uint8_t *file, uint64_t size);                              // in place; the new size, 0: stays as it is
