// What the runtime needs from the machine it runs on. One implementation per target: platform/mac, platform/switch2.
// Times are nanoseconds. Everything the game itself can see (numbers, structs) is in linux_api.h instead.
#ifndef BG3_OS_H
#define BG3_OS_H
#include <stddef.h>
#include <stdint.h>

// ---- Memory
// Zeroed, readable and writable memory at exactly `at`, or NULL if something else is there.
void *os_map_fixed(uint64_t at, size_t size);
// The first of at, at + 4 GiB, at + 8 GiB… where that will work; 0 if there is none. See place.h.
uint64_t os_free_place(uint64_t at, size_t size);

// Memory for translated code: write to `rw`, using `exec` as its address, then seal it. After that `rw` is gone.
typedef struct { uint8_t *rw; uint64_t exec; size_t size; void *priv; } OsCode;
int os_code_alloc(OsCode *c, size_t size);
int os_code_seal(OsCode *c);

uint64_t os_total_memory(void); // what the game may believe the machine has, in bytes
uint64_t os_free_memory(void);

// ---- Waiting on a 32-bit word. A negative timeout means forever. May return early for no reason.
#define OS_TIMED_OUT 1
int os_futex_wait(uint32_t *word, uint32_t expected, int64_t timeout_ns);
void os_futex_wake(uint32_t *word, int count);

// ---- Threads
int os_tid(void);
// Starts a thread that nobody joins at this level. Returns 0, or -1.
int os_thread_start(void (*fn)(void *), void *arg, size_t host_stack);
__attribute__((noreturn)) void os_thread_exit(void);
void os_thread_name(const char *name); // the calling thread
void *os_thread_self(void); // for the next one; NULL if it can't name other threads
void os_thread_name_other(void *thread, const char *name); // does nothing if it has ended
// The threads that computed most since the last call, for a line in the log; with NULL it only starts anew.
void os_thread_times(char *text, size_t size);
uint64_t os_busiest_thread_ns(void); // how long the one that computed most has since the last call; 0: not known
// Where each thread is that has computed since the last call, for profile.c. `got` is called while no thread is held.
// The thread `always` (or NULL) is also looked at while it waits.
// `at` says where to copy from the thread's stack, or 0. It is called while the thread is held, so it must do nothing that could wait.
typedef struct { const char *name; uint64_t pc, x4, sp; int waits; const uint64_t *stack; size_t words; } OsSample; // x4 holds the game's stack pointer in translated code
enum { OS_STACK_WORDS = 1024 }; // at the most
void os_sample_threads(const char *always, uint64_t (*at)(const OsSample *s), void (*got)(void *to, const OsSample *s), void *to);
size_t os_read_other(uint64_t from, void *out, size_t size); // memory that may be gone: how many bytes could be read
uint64_t os_program_start(void);
void os_driver_times(char *text, size_t size); // the same for the graphics driver; without a text it only starts again from zero
uint64_t os_thread_cpu_ns(void); // how long the calling thread has computed
void os_yield(void);
int os_thread_ahead(void); // from now on the calling thread runs before the others whenever it can: only for one that does little. 0: it worked
int os_thread_cores(const char *name, uint32_t n); // threads of that name share the last n cores; 0: any core again. How many there are
int os_thread_prefer(const char *name, int on); // threads of that name ("main": the first) run before the others whenever they can, or no longer. How many there are
void os_sleep_ns(uint64_t ns);
void os_stuck_report(const char *why); // where all threads are, past the log, for a program that stands still. Only from a thread that is ahead of the others
void os_busy_report(const char *why); // the same in short, and only of those that computed since the last one
// The console's mutexes: how long one that is taken is tried for before the thread sleeps (quick_lock.c), and a line in the log. Nothing on the Mac.
void os_locks_try(uint32_t us);
void os_locks_tell(uint32_t frames);
static inline void os_pause(void) { __asm__ volatile("yield" ::: "memory"); }

// ---- Clocks
uint64_t os_monotonic_ns(void);
uint64_t os_realtime_ns(void); // since 1970

// ---- Other
__attribute__((noreturn)) void os_exit(int code); // the whole program, at once, from any thread
void os_random(void *out, size_t size);
void os_log_now(void); // what is in stderr reaches the card before this returns: for what may be the last line before a crash
int os_cpu_count(void);
int bg3_cpus_for_game(void); // what the game is told
#endif
