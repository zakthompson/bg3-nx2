// The log goes to the card in a thread of its own: a line takes a millisecond or more there, and the game prints dozens at
// once while the camera moves. Until then it is in memory; switch2_log_flush writes what is left, for a crash or the end.
// A crash ends the program without a word, and what the system hasn't put onto the card by then is lost: up to 15 s of it. So
// it is told to every LOG_SYNC_S seconds. With BG3_AB=log:<seconds> in turns with leaving it to the system. Every 2 s, over 35 ms were 13.7 instead of
// 12.1 % of the pictures (log 649, 30 turns each): perhaps chance, but one picture in 60 is what it could cost at most. So every 5 s.
#include "switch2.h"
#include "../os/os.h"
#include "../../runtime/src/vk_ab.h"
#include <stdio.h>
#include <unistd.h>
#include <switch.h>

enum { ROOM = 1 << 20, PIECE = 1 << 15 };
#ifndef LOG_SYNC_S
#define LOG_SYNC_S 5
#endif
static char g_ring[ROOM];
static uint64_t g_in, g_out; // bytes ever put in and written
static Mutex g_putting, g_writing;
static int g_fd;

static int write_piece(void) { // with g_writing held; returns how much
    uint64_t in = __atomic_load_n(&g_in, __ATOMIC_ACQUIRE), out = g_out, n = in - out;
    if (n > ROOM - out % ROOM) n = ROOM - out % ROOM;
    if (n > PIECE) n = PIECE;
    if (n) write(g_fd, g_ring + out % ROOM, n);
    __atomic_store_n(&g_out, out + n, __ATOMIC_RELEASE);
    return (int)n;
}
static int g_soon; // BG3_LOG_SOON=1: everything is on the card within a few ms, to see what came last before a crash; else what the last LOG_SYNC_S seconds wrote may be lost
static uint32_t g_syncs, g_longest_us;
void switch2_log_syncs(uint32_t *times, uint32_t *longest_us) {
    *times = __atomic_load_n(&g_syncs, __ATOMIC_RELAXED), *longest_us = __atomic_load_n(&g_longest_us, __ATOMIC_RELAXED);
}
static void writer(void *unused) {
    (void)unused;
    uint64_t synced = os_monotonic_ns();
    int waiting = 0; // something is written, but perhaps not on the card
    for (;;) {
        mutexLock(&g_writing);
        int n = write_piece();
        const int soon = __atomic_load_n(&g_soon, __ATOMIC_RELAXED);
        const uint64_t now = os_monotonic_ns();
        waiting |= n > 0;
        if (waiting && (soon || (now - synced > LOG_SYNC_S * 1000000000ull && !bg3_ab_off("log")))) {
            fsync(g_fd);
            waiting = 0, synced = os_monotonic_ns();
            const uint32_t us = (uint32_t)((synced - now) / 1000);
            __atomic_store_n(&g_syncs, g_syncs + 1, __ATOMIC_RELAXED);
            if (us > g_longest_us) __atomic_store_n(&g_longest_us, us, __ATOMIC_RELAXED);
        }
        mutexUnlock(&g_writing);
        if (n < PIECE) os_sleep_ns(soon ? 5000000 : 100000000);
    }
}
void switch2_log_soon(void) { __atomic_store_n(&g_soon, 1, __ATOMIC_RELAXED); }
static _READ_WRITE_RETURN_TYPE put(struct _reent *r, void *cookie, const char *text, _READ_WRITE_BUFSIZE_TYPE size) {
    (void)r, (void)cookie;
    mutexLock(&g_putting);
    for (size_t i = 0; i < (size_t)size; i++) {
        while (g_in - __atomic_load_n(&g_out, __ATOMIC_ACQUIRE) >= ROOM) os_sleep_ns(1000000);
        g_ring[g_in % ROOM] = text[i];
        __atomic_store_n(&g_in, g_in + 1, __ATOMIC_RELEASE);
    }
    mutexUnlock(&g_putting);
    return size;
}
void switch2_log_start(void) { // stderr is the open file
    g_fd = fileno(stderr);
    if (!os_thread_start(writer, NULL, 0x8000)) stderr->_write = put;
}
void switch2_log_flush(void) {
    fflush(stderr);
    // After a crash the writer may be the one that has stopped, so this doesn't wait for ever.
    int mine = 0;
    for (int i = 0; i < 200 && !(mine = mutexTryLock(&g_writing)); i++) os_sleep_ns(10000000);
    if (!mine) return;
    while (write_piece()) {}
    fsync(g_fd);
    mutexUnlock(&g_writing);
}
