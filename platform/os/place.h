// Where the game's code and data can go. Their translation is made for 0x140000000, and can be moved by whole multiples of
// 4 GiB (runtime/src/move_code.c). The console places its own regions at random, sometimes over that address.
#ifndef BG3_PLACE_H
#define BG3_PLACE_H
#include <stdint.h>
#define PLACE_STEP (1ull << 32)
typedef struct { uint64_t at, size; } PlaceRegion;
// Whether nothing at all is mapped there.
typedef int (*PlaceFree)(uint64_t at, uint64_t size);
// The first of at, at + 4 GiB, at + 8 GiB… that touches none of the regions, is free and ends before `end`; 0 if there is none.
uint64_t place_find(uint64_t at, uint64_t size, uint64_t end, const PlaceRegion *region, int regions, PlaceFree is_free);
#endif
