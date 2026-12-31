// Between the console's own files.
#ifndef BG3_SWITCH2_H
#define BG3_SWITCH2_H
#include <stddef.h>
#include <stdint.h>

int switch2_cpu_caches(uint64_t at); // whether the processor's cache is used for the memory there
int switch2_core_idle(int core, uint64_t *ticks); // how long that core has been idle in all; 0: not a core of ours
void switch2_busy_threads(char *text, size_t size, double frames); // which threads compute most, since the last call
void switch2_start_monitor(void);
void switch2_clock_end(void); // the processor back at its normal rate, if it was raised (monitor.c)
void switch2_memory_test(const char *file); // tells in the log which ways of mapping memory in pieces work; `file` is one to read
void switch2_stack_test(const char *path); // does looking at another thread's stack crash?
void switch2_translate_test(const char *threads, const char *bin, const char *to); // "5,3": the time with 5 threads, then with 3
void switch2_net_test(void); // how long the system keeps the memory lent to it for the network
void switch2_card_test(const char *path); // tells in the log how fast this file on the card can be read
void switch2_page_test(void); // tells in the log how much time looking up pages takes
extern volatile int g_switch2_closing; // the player has closed the program from the HOME menu (devices_switch2.c)
void switch2_stuck_file(const char *path); // for os_stuck_report; made at the start, as nothing may be left that could open it later
void switch2_log_start(void); // from now on a thread writes stderr to its file
void switch2_log_soon(void);  // and has it on the card at once
void switch2_log_flush(void);
void switch2_log_syncs(uint32_t *times, uint32_t *longest_us); // how often it was put onto the card so far, and the longest that took
void switch2_error_reports(int newest, int all_names); // what is about crashes among the system's newest reports, into the log
#endif
