// Small runs of 4 KiB pages, cut from larger chunks. The game keeps tens of thousands of small file pieces mapped, and
// unmaps parts of them. Thread-safe; memory isn't cleared.
#ifndef BG3_PLATFORM_PAGES_H
#define BG3_PLATFORM_PAGES_H
#include <stddef.h>

enum { PAGES_PAGE = 0x1000, PAGES_CHUNK = 4 << 20, PAGES_MOST = 1 << 20 }; // the last: the largest run it gives

void *pages_alloc(size_t size);           // NULL: out of memory
int pages_free(void *at, size_t size);    // 0: these aren't all pages of one chunk
int pages_owns(const void *at, size_t size);
size_t pages_taken(void);                 // bytes in chunks
#endif
