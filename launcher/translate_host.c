// What the translator (runtime/src/translate.c, rt/) needs of its program, for the launcher: threads, a clock, memory, a log.
#include "translate_host.h"
#include "../platform/os/os.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static char g_log[512];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
void translate_log(const char *path) { snprintf(g_log, sizeof g_log, "%s", path); }

void os_thread_name(const char *name) { (void)name; }
void os_sleep_ns(uint64_t ns) { nanosleep(&(struct timespec){(time_t)(ns / 1000000000), (long)(ns % 1000000000)}, NULL); }
uint64_t os_monotonic_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000 + (uint64_t)t.tv_nsec;
}
typedef struct { void (*f)(void *); void *to; } Start;
static void *run(void *p) {
    const Start s = *(Start *)p;
    free(p);
#ifdef __SWITCH__
    void switch2_spread(void);
    switch2_spread();
#endif
    s.f(s.to);
    return NULL;
}
int os_thread_start(void (*f)(void *), void *to, size_t stack) {
    Start *s = malloc(sizeof *s);
    pthread_attr_t a;
    pthread_t t;
    if (!s) return -1;
    *s = (Start){f, to};
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, stack);
    const int failed = pthread_create(&t, &a, run, s);
    pthread_attr_destroy(&a);
    if (failed) free(s);
    else pthread_detach(t); // refused on the console (88): the stacks stay until the launcher ends. It translates once
    return failed ? -1 : 0;
}

void *bg3_rt_alloc(size_t size, size_t align) { return align <= 16 ? malloc(size) : aligned_alloc(align, (size + align - 1) & ~(align - 1)); }
void bg3_rt_free(void *p) { free(p); }
void bg3_rt_log(const char *text, size_t n) {
    pthread_mutex_lock(&g_lock);
    FILE *f = g_log[0] ? fopen(g_log, "a") : NULL;
    if (f) fprintf(f, "%.*s\n", (int)n, text), fclose(f);
    pthread_mutex_unlock(&g_lock);
}
void bg3_rt_abort(void) { abort(); }
void *bg3_rt_x87(void) { return NULL; } // only code that runs needs it
#ifndef __SWITCH__
void rust_eh_personality(void) {} // named by Rust's ready-made library for the Mac, although nothing is ever caught
#endif
