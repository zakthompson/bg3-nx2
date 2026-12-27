// Lets waits.c in the runtime measure what a thread waits for (BG3_WAITS). Nobody measures unless `os_waits` is set, and then
// each of these is only a look at that pointer.
#ifndef BG3_WAITS_H
#define BG3_WAITS_H
#include "os.h"
typedef struct {
    int (*futex_wait)(uint32_t *word, uint32_t expected, int64_t timeout_ns);
    void (*futex_wake)(uint32_t *word, int count);
    void (*sleep)(uint64_t ns);
    void (*spun)(uint32_t row, uint64_t since); // after a yield: the how manyth in a row it was, and when it began
    void (*from_native)(const char *kind, const void *stub); // which of the game's calls the next waits belong to: the stub's stack
    void (*from_cpu)(const char *kind, const void *cpu);     // the same for calls with an SeCpu
    void (*begin)(const char *kind, const void *cpu); // a call that may wait where this can't look, in the driver for example: until
    void (*end)(void);                                // `end`, all that isn't the thread's own computing is one wait
    void (*system)(uint64_t run, int in);             // systems.c: this thread begins (1) or ends (0) the system with this function
} OsWaits;
extern const OsWaits *os_waits; // sync.c

static inline const OsWaits *waits(void) { return __builtin_expect(os_waits != NULL, 0) ? os_waits : NULL; }
static inline int waits_futex_wait(uint32_t *word, uint32_t expected, int64_t timeout_ns) {
    return waits() ? os_waits->futex_wait(word, expected, timeout_ns) : os_futex_wait(word, expected, timeout_ns);
}
static inline void waits_futex_wake(uint32_t *word, int count) {
    if (waits()) os_waits->futex_wake(word, count);
    else os_futex_wake(word, count);
}
static inline void waits_sleep(uint64_t ns) {
    if (waits()) os_waits->sleep(ns);
    else os_sleep_ns(ns);
}
// First thing in a function that translated code calls with native arguments. The stub that called it has the game's registers on
// the stack, right above this function's own frame.
#ifdef __clang__ // its __builtin_dwarf_cfa forgets, on ARM, the two registers between x29's place and the caller's stack
#define WAITS_STUB ((const char *)__builtin_frame_address(0) + 16)
#else
#define WAITS_STUB __builtin_dwarf_cfa()
#endif
#define WAITS_FROM(kind) do { if (waits()) os_waits->from_native(kind, WAITS_STUB); } while (0)
#define WAITS_FROM_CPU(kind, c) do { if (waits()) os_waits->from_cpu(kind, c); } while (0)
#define WAITS_BEGIN(kind, c) do { if (waits()) os_waits->begin(kind, c); } while (0)
#define WAITS_END() do { if (waits()) os_waits->end(); } while (0)
#endif
