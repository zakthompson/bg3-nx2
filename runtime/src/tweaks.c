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
    uint32_t at, expected, with; // `with` is a movz; the number goes into it
    int least, most;
} tweak[] = {
    // How many cascades the sun's shadow has. The level says 4; each is a map of 1024x1024 with its own pass over the models.
    {"BG3_SUN_CASCADES", 0x143f06090, 0x24, 0x3941c000 /* ldrb w0, [x0, #112] */, 0x52800000 /* mov w0, #n */, 1, 4},
    // The game's allocator (mimalloc) gives memory back with madvise and then uses it again without a word, as Linux allows. This
    // is where it says whether it has to announce the next use; with 1 it does, by mprotect. For platform/os/pieces.h.
    {"BG3_PIECES", 0x1477bc190, 0x5cc, 0x52800005 /* mov w5, #0 */, 0x52800005, 0, 1},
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
            uint32_t with = tweak[t].with | (uint32_t)n << 5;
            memcpy(code + f[i].off + tweak[t].at, &with, 4);
        }
        else unsetenv(tweak[t].name); // so that nothing relies on it
        fprintf(stderr, "[code] %s=%d%s\n", tweak[t].name, n, ok ? "" : ": not possible, left as it was");
    }
}
