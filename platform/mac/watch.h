// Which memory the drawing uses that the update of the next frame then changes (BG3_WATCH); see watch.c.
#ifndef BG3_MAC_WATCH_H
#define BG3_MAC_WATCH_H
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
int watch_wanted(void);
void watch_start(uint8_t *from, size_t size);         // the range of pieces.h, which has to be shared memory
void watch_globals(uint8_t *from, size_t size);       // the game's own variables, before it runs
int watch_fault(siginfo_t *si, void *context);        // 1: that was ours, go on
void watch_new(void *at, size_t size), watch_gone(void *at, size_t size); // a piece got memory, or lost it
void *watch_way_in(const void *at);                   // the same memory where the kernel may always use it; else `at`
uint64_t watch_clock(uint64_t now);                   // the time for the game, which hardly goes on while a frame is watched
#endif
