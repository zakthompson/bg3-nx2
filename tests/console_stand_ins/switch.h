#pragma once
// Just enough of the console's library to try platform/switch2/log.c on the Mac. Its Mutex, too, is free when it is zero.
#include <os/lock.h>
#include <sys/types.h>
typedef os_unfair_lock Mutex;
#define mutexLock os_unfair_lock_lock
#define mutexUnlock os_unfair_lock_unlock
#define mutexTryLock os_unfair_lock_trylock
