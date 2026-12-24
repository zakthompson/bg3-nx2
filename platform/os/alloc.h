// The game's malloc family. The same functions everywhere the runtime touches memory the game may free.
#ifndef BG3_ALLOC_H
#define BG3_ALLOC_H
#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#ifdef __APPLE__
#include <malloc/malloc.h>
static inline size_t lx_usable_size(void *p) { return p ? malloc_size(p) : 0; }
#else
#include <malloc.h>
static inline size_t lx_usable_size(void *p) { return p ? malloc_usable_size(p) : 0; }
static inline int lx_posix_memalign(void **out, size_t align, size_t size) {
    void *p = memalign(align, size);
    if (!p) return ENOMEM;
    *out = p;
    return 0;
}
#define posix_memalign lx_posix_memalign
#endif
#define malloc_usable_size lx_usable_size
#endif
