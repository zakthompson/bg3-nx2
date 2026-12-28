// Which of the game's memory is used at all: takes away the access to everything in pieces.h, and notes what is asked for again.
// BG3_TOUCH=<folder>: kill -INFO begins; every further one writes what was touched since then to <folder>/touch-<n>.bin, a byte for
// each 16 KiB from the first piece's address on (tools/heap.py). kill -WINCH begins anew. Only with BG3_PIECES=1.
// BG3_TOUCH_WHO=<MiB>[:<MiB>]: which of the game's functions use the blocks of at least (and at most) that size; in the log every 15 s.
#ifndef BG3_MAC_TOUCH_H
#define BG3_MAC_TOUCH_H
#include <stddef.h>
#include <stdint.h>
void touch_start(void);
void touch_order(int sig);
void touch_end(void); // gives all access back, for a snapshot
int touch_fault(void *at, uint64_t pc, uint64_t lr); // 1: that was ours, go on
void touch_all(const void *at, size_t size);  // before the kernel is given memory: it doesn't ask, it fails
void touch_new(void *at, size_t size), touch_gone(void *at, size_t size); // a piece got memory, or lost it
extern uint64_t (*touch_game_function)(size_t pc, size_t *off); // which of the game's functions this translated code is; main.c sets it
void touch_range(void *at, size_t size); // the game asked for these addresses
#endif
