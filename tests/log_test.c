// platform/switch2/log.c: nothing is lost or mixed up, with many threads and more text than it has room for, and
// it is told to go onto the card every so often (here each second) while there is something new, and not when there isn't.
#include <assert.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../platform/os/os.h"
#include "console_stand_ins/switch.h"
// The console's FILE has a function that writes; the Mac's has another one.
#define _READ_WRITE_RETURN_TYPE ssize_t
#define _READ_WRITE_BUFSIZE_TYPE size_t
struct _reent;
static struct { ssize_t (*_write)(struct _reent *, void *, const char *, size_t); int fd; } g_err;
#undef stderr
#define stderr (&g_err)
#define fileno(f) ((f)->fd)
#define fflush(f) 0
static int g_told, g_old_way;
static int tell_card(int fd) { (void)fd; return __atomic_add_fetch(&g_told, 1, __ATOMIC_SEQ_CST), 0; }
#define fsync tell_card
int bg3_ab_off(const char *name) { return !strcmp(name, "log") && __atomic_load_n(&g_old_way, __ATOMIC_SEQ_CST); }
#define LOG_SYNC_S 1
#include "../platform/switch2/log.c"

enum { THREADS = 6, LINES = 30000 };
static void *print(void *arg) {
    for (int i = 0; i < LINES; i++) {
        char line[64];
        int n = snprintf(line, sizeof line, "%d %d some text\n", (int)(intptr_t)arg, i);
        assert(g_err._write(NULL, NULL, line, (size_t)n) == n);
    }
    return NULL;
}
int main(void) {
    char path[] = "/tmp/log_test.XXXXXX";
    g_err.fd = mkstemp(path);
    switch2_log_start();
    assert(g_err._write);
    pthread_t t[THREADS];
    for (int i = 0; i < THREADS; i++) pthread_create(&t[i], NULL, print, (void *)(intptr_t)i);
    for (int i = 0; i < THREADS; i++) pthread_join(t[i], NULL);
    switch2_log_flush();
    FILE *f = fopen(path, "r");
    char line[64];
    int next[THREADS] = {0}, all = 0;
    while (fgets(line, sizeof line, f)) {
        int who, i;
        char rest[32];
        assert(sscanf(line, "%d %d %31[^\n]", &who, &i, rest) == 3 && who < THREADS && i == next[who]++ && !strcmp(rest, "some text"));
        all++;
    }
    assert(all == THREADS * LINES);
    unlink(path);
    fclose(f);
    // one line: once onto the card within about a second, and then no more
    os_sleep_ns(1300000000ull);
    int told = __atomic_load_n(&g_told, __ATOMIC_SEQ_CST);
    g_err._write(NULL, NULL, "one\n", 4);
    os_sleep_ns(1500000000ull);
    assert(__atomic_load_n(&g_told, __ATOMIC_SEQ_CST) == told + 1);
    os_sleep_ns(1300000000ull);
    assert(__atomic_load_n(&g_told, __ATOMIC_SEQ_CST) == told + 1);
    __atomic_store_n(&g_old_way, 1, __ATOMIC_SEQ_CST);
    g_err._write(NULL, NULL, "two\n", 4);
    os_sleep_ns(1500000000ull);
    assert(__atomic_load_n(&g_told, __ATOMIC_SEQ_CST) == told + 1);
    uint32_t times, longest;
    switch2_log_syncs(&times, &longest);
    assert(times >= 1);
    puts("ok");
}
