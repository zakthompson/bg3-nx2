#pragma once
#include <stdint.h>
typedef struct { uint64_t at, size; } MoveImage; // where the translation expects a file of the game
typedef struct { uint32_t literals, pairs, others, left, lost; } MoveCount;
// Changes the translated code, before it runs, for a game that is `by` (a multiple of 4 GiB) higher in memory than usual.
// `fns` are the image's functions (nxi.rs: FnEntry), `count` of them.
MoveCount bg3_move_code(const void *fns, uint32_t count, uint8_t *code, uint64_t size, const MoveImage *image, int images, uint64_t by);
