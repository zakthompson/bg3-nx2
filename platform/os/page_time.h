// How long one access takes when the accesses are spread over many pages. The same number of cache lines, once close together and
// once far apart: if far apart takes longer, the processor is looking up pages, and larger ones would help.
#ifndef BG3_PLATFORM_PAGE_TIME_H
#define BG3_PLATFORM_PAGE_TIME_H
#include "os.h"
#include <stdint.h>

enum { PAGE_TIME_LINE = 64 };
// Where the i-th of the lines is: one in each step, at changing places in it so that they don't all fall into the same cache set.
static inline uint64_t page_time_at(uint32_t i, uint64_t step) {
    return i * step + (step > PAGE_TIME_LINE ? (uint64_t)(i * 37u) % (step / PAGE_TIME_LINE) * PAGE_TIME_LINE : 0);
}
// The next line: visits all of them (a power of two) in an order that can't be guessed ahead.
static inline uint32_t page_time_next(uint32_t i, uint32_t lines) { return (i * 1664525u + 1013904223u) & (lines - 1); }

// ns for each access, the best of several rounds. Each waits for the one before.
static inline double page_time_read(const volatile uint8_t *from, uint64_t step, uint32_t lines) {
    double best = 1e9;
    for (int round = 0; round < 6; round++) {
        uint32_t i = 0;
        const uint64_t t = os_monotonic_ns();
        for (uint32_t n = 0; n < lines; n++) {
            uint32_t v = from[page_time_at(i, step)];
            __asm__("eor %w0, %w0, %w0" : "+r"(v)); // always 0, but only known after the read
            i = page_time_next(i + v, lines);
        }
        const double ns = (double)(os_monotonic_ns() - t) / lines;
        if (round && ns < best) best = ns; // the first fills the caches
    }
    return best;
}
// The same with calls; every line has to begin with a `ret`.
static inline double page_time_call(const uint8_t *from, uint64_t step, uint32_t lines) {
    double best = 1e9;
    for (int round = 0; round < 6; round++) {
        uint32_t i = 0;
        const uint64_t t = os_monotonic_ns();
        for (uint32_t n = 0; n < lines; n++) {
            ((void (*)(void))(uintptr_t)(from + page_time_at(i, step)))();
            i = page_time_next(i, lines);
        }
        const double ns = (double)(os_monotonic_ns() - t) / lines;
        if (round && ns < best) best = ns;
    }
    return best;
}
#endif
