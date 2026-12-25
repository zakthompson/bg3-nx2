#include "touch.h"
#include "../os/pieces.h"
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

enum { UNIT = 0x4000, NOTHING = 0, AWAY = 1, TOUCHED = 2, NEW = 3 };
static const size_t UNITS = (32ull << 30) / UNIT;
static uint8_t *g_state;
static volatile sig_atomic_t g_order;
static int g_watching;
static uint8_t *g_from;

static size_t unit(const void *at) { return (size_t)((const uint8_t *)at - g_from) / UNIT; }
static void take_away(void *at, void *unused) {
    (void)unused;
    for (size_t i = unit(at), e = i + PIECE / UNIT; i < e; i++) __atomic_store_n(&g_state[i], AWAY, __ATOMIC_RELEASE);
    mprotect(at, PIECE, PROT_NONE);
}
static void begin(void) {
    __atomic_store_n(&g_watching, 1, __ATOMIC_RELEASE);
    pieces_each(take_away, NULL);
    fprintf(stderr, "[touch] begins, %zu MiB\n", pieces_taken() >> 20);
}
static void write_down(void) {
    static int n;
    char path[600];
    snprintf(path, sizeof path, "%s/touch-%d.bin", getenv("BG3_TOUCH"), n);
    const int f = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    size_t count[4] = {0};
    for (size_t i = 0; i < UNITS; i++) count[g_state[i] & 3]++;
    if (f >= 0) (void)!write(f, g_state, UNITS), close(f);
    fprintf(stderr, "[touch] %d: %zu MiB touched, %zu not, %zu new\n", n++, count[TOUCHED] >> 6, count[AWAY] >> 6, count[NEW] >> 6);
}
static void *watch(void *unused) {
    for (;; usleep(20000)) {
        const int order = g_order;
        if (!order) continue;
        g_order = 0;
        if (order == SIGWINCH || !g_watching) begin();
        else write_down();
    }
    return unused;
}
void touch_order(int sig) { g_order = sig; }
void touch_start(void) {
    if (!getenv("BG3_TOUCH") || !pieces_on()) return;
    g_from = pieces_from();
    g_state = mmap(NULL, UNITS, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    pthread_t t;
    pthread_create(&t, NULL, watch, NULL);
}
int touch_fault(void *at) {
    if (!g_state || !pieces_owns(at)) return 0;
    uint8_t *s = &g_state[unit(at)];
    if (__atomic_load_n(s, __ATOMIC_ACQUIRE) == NOTHING) return 0;
    if (__atomic_load_n(s, __ATOMIC_ACQUIRE) == AWAY) __atomic_store_n(s, TOUCHED, __ATOMIC_RELEASE);
    return !mprotect((void *)((uintptr_t)at & ~(uintptr_t)(UNIT - 1)), UNIT, PROT_READ | PROT_WRITE);
}
void touch_all(const void *at, size_t size) {
    if (!__atomic_load_n(&g_watching, __ATOMIC_ACQUIRE) || !size || !pieces_owns(at)) return;
    for (uintptr_t p = (uintptr_t)at; p < (uintptr_t)at + size; p = (p | (UNIT - 1)) + 1) (void)*(volatile const uint8_t *)p;
}
void touch_new(void *at, size_t size) {
    if (g_state) for (size_t i = unit(at), e = i + size / UNIT; i < e; i++) __atomic_store_n(&g_state[i], NEW, __ATOMIC_RELEASE);
}
void touch_gone(void *at, size_t size) {
    if (g_state) for (size_t i = unit(at), e = i + size / UNIT; i < e; i++) __atomic_store_n(&g_state[i], NOTHING, __ATOMIC_RELEASE);
}
static void give_back(void *at, void *unused) { (void)unused; mprotect(at, PIECE, PROT_READ | PROT_WRITE); }
void touch_end(void) {
    if (!__atomic_exchange_n(&g_watching, 0, __ATOMIC_ACQ_REL)) return;
    pieces_each(give_back, NULL);
}
