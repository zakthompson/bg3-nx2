// Between the console's own files.
#ifndef BG3_SWITCH2_H
#define BG3_SWITCH2_H
#include <stdint.h>

int switch2_core_idle(int core, uint64_t *ticks); // how long that core has been idle in all; 0: not a core of ours
void switch2_start_monitor(void);
#endif
