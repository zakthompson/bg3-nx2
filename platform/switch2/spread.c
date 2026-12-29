// For programs without os_switch2.c (the launcher): lets the calling thread run on every core that the program may use. A new
// thread stays on one core otherwise.
#include <switch.h>
void switch2_spread(void) {
    u64 mask = 0;
    if (R_SUCCEEDED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) && mask) svcSetThreadCoreMask(CUR_THREAD_HANDLE, -1, (u32)mask);
}
