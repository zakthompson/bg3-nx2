// The log goes to the card in a thread of its own: a line takes a millisecond or more there, and the game prints dozens at
// once while the camera moves. Until then it is in memory; switch2_log_flush writes what is left, for a crash or the end.
#include "switch2.h"
#include "../os/os.h"
#include <stdio.h>
#include <unistd.h>
#include <switch.h>

enum { ROOM = 1 << 20, PIECE = 1 << 15 };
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
static int g_soon; // BG3_LOG_SOON=1: everything is on the card within a few ms, to see what came last before a crash; else what the last 15 s wrote may be lost
static void writer(void *unused) {
    (void)unused;
    for (;;) {
        mutexLock(&g_writing);
        int n = write_piece();
        const int soon = __atomic_load_n(&g_soon, __ATOMIC_RELAXED);
        if (soon && n) fsync(g_fd);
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
