// Addresses first, memory later: the game's allocator reserves large ranges, announces what it is about to use, and gives back
// what it no longer needs. Linux fills in memory on first use; the console's kernel can't, so this does it by the announcements,
// in pieces of 2 MiB. Thread-safe. Only with BG3_PIECES=1, which also makes the
// allocator announce again what it gave back (runtime/src/tweaks.c); by itself it uses that without a word.
#ifndef BG3_PLATFORM_PIECES_H
#define BG3_PLATFORM_PIECES_H
#include <stddef.h>
#include <stdint.h>

enum { PIECE = 2 << 20, PIECES_ALIGN = 32 << 20, PIECES_LEAST = 16 << 20 }; // the last: smaller ranges aren't worth it

// What the platform provides. back: memory that reads as zero, 0 if it worked.
typedef struct {
    int (*back)(void *at, size_t size);
    void (*unback)(void *at, size_t size);
    int (*is_free)(void *at, size_t size); // whether nobody else has taken any of these addresses. NULL: nobody can
} PiecesHow;
int pieces_start(void *range, size_t size, PiecesHow how); // range: free addresses on a PIECES_ALIGN boundary. 0: fine
int pieces_wanted(void); // BG3_PIECES=1
int pieces_on(void);
int pieces_owns(const void *at);
// The game's allocator (mimalloc) reserves ranges of 64 MiB and doubles that after every eighth. It takes about three more with each load of
// a save, so before long they'd be of 1, 2 and 4 GiB and use up any addresses. Without such a range it asks for just what it needs.
// pieces_ahead: whether this is such a range, from 1 GiB. pieces_too_large: the same, and says so in the log; 1: refuse it, with ENOMEM.
int pieces_ahead(size_t size, int usable);
int pieces_too_large(size_t size, int usable);
void *pieces_map(size_t size, int usable);      // usable: with memory at once. NULL: no addresses or no memory
void pieces_unmap(void *at, size_t size);
int pieces_use(void *at, size_t size);          // 0: fine, -1: no memory
void pieces_give_back(void *at, size_t size);   // reads as zero after the next pieces_use
// What Linux's calls mean for such a range. They return 0, or -1 if there is no memory.
int pieces_protect(void *at, size_t size, int prot);
int pieces_advise(void *at, size_t size, int advice);
int pieces_replace(void *at, size_t size, int prot); // mmap over a part of it: reads as zero
void pieces_each(void (*one)(void *at, void *with), void *with); // for every piece with memory, while none can come or go
uint8_t *pieces_from(void);
int pieces_snapshot(int file); // all of it as it is, for tools/heap.py; usable in a signal handler. 0: fine
size_t pieces_taken(void), pieces_reserved(void); // bytes with memory, bytes of addresses
#endif
