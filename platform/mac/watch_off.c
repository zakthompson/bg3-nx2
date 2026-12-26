// watch.h for the tests, which don't have the game's runtime that watch.c needs.
#include "watch.h"
#define WEAK __attribute__((weak))
WEAK int watch_wanted(void) { return 0; }
WEAK void watch_start(uint8_t *from, size_t size) { (void)from, (void)size; }
WEAK void watch_new(void *at, size_t size) { (void)at, (void)size; }
WEAK void watch_gone(void *at, size_t size) { (void)at, (void)size; }
WEAK void *watch_way_in(const void *at) { return (void *)(uintptr_t)at; }
WEAK uint64_t watch_clock(uint64_t now) { return now; }
