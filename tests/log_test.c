// platform/switch2/log.c: nothing is lost or mixed up, with many threads and more text than it has room for.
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
    puts("ok");
}
