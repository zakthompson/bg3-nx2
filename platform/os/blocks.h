// Blocks of memory with any alignment, cut from regions of 288 MiB or more in steps of 64 KiB.
//
// The console's allocator (mimalloc in libounce) keeps nearly the whole heap for alignments up to 64 KiB. Anything
// stricter comes from what is left beside it, at most 128 MiB. The game wants its blocks on 32 MiB boundaries, so this
// asks for regions without an alignment and finds the boundaries itself. A region has room for eight of those and 32 MiB for
// what is smaller; other sizes left larger gaps (tests/console_heap_test.c). Thread-safe; memory isn't cleared.
#ifndef BG3_PLATFORM_BLOCKS_H
#define BG3_PLATFORM_BLOCKS_H
#include <stddef.h>

enum { BLOCKS_STEP = 0x10000, BLOCKS_REGION = 288 << 20 };

void *blocks_alloc(size_t size, size_t align); // align: a power of two. NULL: out of memory
void blocks_free(void *at, size_t size);       // with the size it was asked for
size_t blocks_taken(void);                     // bytes in regions
#endif
