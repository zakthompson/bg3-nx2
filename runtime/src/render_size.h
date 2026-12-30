#pragma once
// The size at which the world is drawn changes while the game runs; see render_size.c.
#include <stdint.h>
// Puts the hook into the translated code before it is sealed. 0: not asked for, or the code isn't what was expected.
int bg3_render_size_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at, uint64_t moved);

// Which size to draw at, from how long the graphics chip works. A step down comes soon, a step up only after a longer time in which the
// larger size would have fitted all along; if that turns out wrong at once, the next try waits longer.
enum { BG3_SIZES = 6 };
typedef struct {
    int step[BG3_SIZES], steps;  // heights to choose from, smallest first
    uint32_t budget_us;          // the chip's time per frame that is to be kept
    int at;                      // place in step[]
    uint32_t over, calm, wait, since; // frames: too slow (weighted), fits the next size, needed before going up, since the last change
    uint32_t most, heavy_n;      // the longest of the calm ones, us; how many were too slow,
    uint64_t heavy;              // and what they took together
} RenderSize;
int bg3_render_read(const char *s, RenderSize r[2]);        // "<height>,<height>…:<ms>", smallest first; after a / the same for docked. 0: can't be read
int bg3_render_next(RenderSize *r, uint32_t chip_us);       // with each frame that has been measured: the place in step[] to draw at
