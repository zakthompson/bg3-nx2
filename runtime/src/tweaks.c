// Changes single instructions of the translated game before it starts, for limits that the game has no setting for. Each entry
// names a function of the game, the instruction expected at an offset in its translation, and what replaces it. If something
// else is there, because the translator or the game changed, the entry is skipped and the log says so.
#include "tweaks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64 };

static const struct {
    const char *name; // the environment variable with the number
    uint64_t fn;
    uint32_t at, expected, with; // `with` is a movz; the number goes into it, times `unit`
    int least, most, unit;
} tweak[] = {
    // How many cascades the sun's shadow has. The level says 4; each is a map of 1024x1024 with its own pass over the models.
    {"BG3_SUN_CASCADES", 0x143f06090, 0x24, 0x3941c000 /* ldrb w0, [x0, #112] */, 0x52800000 /* mov w0, #n */, 1, 4, 1},
    // The game's allocator (mimalloc) gives memory back with madvise and then uses it again without a word, as Linux allows. This
    // is where it says whether it has to announce the next use; with 1 it does, by mprotect. For platform/os/pieces.h.
    {"BG3_PIECES", 0x1477bc190, 0x5cc, 0x52800005 /* mov w5, #0 */, 0x52800005, 0, 1, 1},
    // MiB for the cache that streamed textures are drawn from. The game takes 384 or 640 (more on big cards) by the size of the
    // heaps, but on a chip it takes for an integrated one it only counts heaps that are not the chip's own. The console has none
    // such, so it guesses 4096 MiB and takes 640, whatever BG3_VRAM_CAP_MB says. This is the last step of that choice.
    {"BG3_TILE_CACHE_MB", 0x143230840, 0xdc, 0x1a81a001 /* csel w1, w0, w1, ge */, 0x52a00001 /* mov w1, #n, lsl #16 */, 64, 640, 16},
    // MiB of the first block of memory through which all uploads to the graphics chip go, 88. When nothing fits, the game adds another block, of
    // this size or as large as is needed.
    {"BG3_STAGING_MB", 0x1435c6a50, 0x23c, 0x72a0b002 /* movk w2, #0x580, lsl #16 */, 0x52a00002 /* mov w2, #n, lsl #16 */, 8, 88, 16},
    // How hard libwebp tries to make that picture small: its "method", 0 to 6. The game says 2.
    {"BG3_SAVE_METHOD", 0x14321da80, 0xb8, 0x52800056 /* mov w22, #2 */, 0x52800016 /* mov w22, #n */, 0, 6, 1},
};

void bg3_tweak_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size) {
    const Fn *f = (const Fn *)(meta + HEADER);
    for (size_t t = 0; t < sizeof tweak / sizeof *tweak; t++) {
        const char *v = getenv(tweak[t].name);
        if (!v || !*v) continue;
        int n = atoi(v);
        uint32_t i = 0, there = 0;
        while (i < fns && f[i].va != tweak[t].fn) i++;
        if (i < fns && (uint64_t)f[i].off + tweak[t].at + 4 <= code_size) memcpy(&there, code + f[i].off + tweak[t].at, 4);
        int ok = there == tweak[t].expected && n >= tweak[t].least && n <= tweak[t].most;
        if (ok) {
            uint32_t with = tweak[t].with | (uint32_t)(n * tweak[t].unit) << 5;
            memcpy(code + f[i].off + tweak[t].at, &with, 4);
        }
        else unsetenv(tweak[t].name); // so that nothing relies on it
        fprintf(stderr, "[code] %s=%d%s\n", tweak[t].name, n, ok ? "" : ": not possible, left as it was");
    }
}
