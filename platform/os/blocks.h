// Blocks of memory with any alignment, cut from regions of 800 MiB in steps of 64 KiB.
//
// The console's allocator (mimalloc in libounce) keeps nearly the whole heap for alignments up to 64 KiB. Anything
// stricter comes from what is left beside it, at most 128 MiB. The game wants its blocks on 32 MiB boundaries, so this
// asks for regions without an alignment and finds the boundaries itself. The allocator also loses room at each region's end,
// as nothing of 16 MiB or more may cross the borders of its 32 MiB chunks: with regions of 288 MiB, 668 MiB stayed unusable in
// Act 3, with 800 MiB 256 (tests/console_heap_test.c). So the console takes nearly everything in one region at the start
// (blocks_reserve). Requests of 8 MiB or more are cut from a region's end and the others from its beginning: what comes and
// goes in small pieces then leaves no gaps between the large ones. Thread-safe; memory isn't cleared.
#ifndef BG3_PLATFORM_BLOCKS_H
#define BG3_PLATFORM_BLOCKS_H
#include <stddef.h>

enum { BLOCKS_STEP = 0x10000, BLOCKS_REGION = 800 << 20, BLOCKS_LEFT_MB = 768 }; // LEFT: what the console leaves to its allocator, see big_malloc.c

void *blocks_alloc(size_t size, size_t align); // align: a power of two. NULL: out of memory
void blocks_free(void *at, size_t size);       // with the size it was asked for
size_t blocks_taken(void);                     // bytes in regions
size_t blocks_unused(void);                    // of these, not in use
size_t blocks_largest(void);                   // the longest stretch of that in one piece
int blocks_reserve(size_t size);               // a region of this size, now; -1: there is no room for it
#endif
