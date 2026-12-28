#include "touch.h"
#include "../os/pieces.h"
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

uint64_t (*touch_game_function)(size_t pc, size_t *off);

enum { UNIT = 0x4000, NOTHING = 0, AWAY = 1, TOUCHED = 2, NEW = 3, EVER = 4 };
static const size_t UNITS = (32ull << 30) / UNIT;
static uint8_t *g_state;
static volatile sig_atomic_t g_order;
static int g_watching;
static uint8_t *g_from;

// BG3_TOUCH_WHO=<MiB>[:<MiB>]: instead, who uses the blocks of at least (and at most) that size. The allocator's own regions have 128 and 256; with those the game nearly stands still. Every 300 ms they lose their access again; the function behind each fault is counted, and every 15 s the list goes to the log, with how much of each block was ever used.
enum { SPANS = 16, WHO = 4096 };
static struct { uint8_t *at; size_t size; } g_span[SPANS];
static struct { uint64_t fn; uint32_t n[SPANS]; } g_who[WHO];
static size_t g_large, g_largest;
static int span(const void *at) { // SPANS: in none
    int s = 0;
    while (s < SPANS && !((const uint8_t *)at >= g_span[s].at && (const uint8_t *)at < g_span[s].at + g_span[s].size)) s++;
    return s;
}
static void who(const void *at, uint64_t pc, uint64_t lr) {
    const int s = span(at);
    size_t off = 0;
    uint64_t fn = touch_game_function ? touch_game_function(pc, &off) : 0;
    if (!fn && touch_game_function) fn = touch_game_function(lr, &off); // memcpy and the like: who called it
    const uint64_t key = fn ? fn : 1;
    for (uint32_t i = (uint32_t)(key * 0x9e3779b97f4a7c15ull >> 52), k = 0; k < WHO && s < SPANS; k++, i = (i + 1) % WHO) {
        uint64_t was = 0;
        if (__atomic_compare_exchange_n(&g_who[i].fn, &was, key, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED) || was == key) {
            __atomic_fetch_add(&g_who[i].n[s], 1, __ATOMIC_RELAXED);
            return;
        }
    }
}
static size_t unit(const void *at) { return (size_t)((const uint8_t *)at - g_from) / UNIT; }
static void take_away(void *at, void *unused) {
    (void)unused;
    for (size_t i = unit(at), e = i + PIECE / UNIT; i < e; i++) __atomic_store_n(&g_state[i], AWAY | (g_state[i] & EVER), __ATOMIC_RELEASE);
    mprotect(at, PIECE, PROT_NONE);
}
static void take_large(void *at, void *unused) {
    if (span(at) < SPANS) take_away(at, unused);
}
static void *watch_large(void *unused) {
    for (uint32_t round = 1;; round++) {
        usleep(300000);
        if (round % 50) {
            pieces_each(take_large, NULL);
            continue;
        }
        for (int s = 0; s < SPANS; s++) {
            if (!g_span[s].size) continue;
            size_t there = 0, open = 0, ever = 0, last = 0, first = unit(g_span[s].at);
            for (size_t i = unit(g_span[s].at), e = i + g_span[s].size / UNIT; i < e; i++) there += (g_state[i] & 3) != NOTHING, open += (g_state[i] & 3) == TOUCHED, ever += g_state[i] >> 2, last = g_state[i] & EVER ? i + 1 - first : last;
            fprintf(stderr, "[touch] block %d: %zu MiB at %p, %zu with memory, %zu used in the last 0.3 s, %zu ever, the last of them at %zu\n", s, g_span[s].size >> 20, (void *)g_span[s].at, there >> 6, open >> 6, ever >> 6, last >> 6);
            for (int i = 0; i < WHO; i++)
                if (g_who[i].n[s]) fprintf(stderr, "[touch] who %d %llx %u\n", s, (unsigned long long)g_who[i].fn, g_who[i].n[s]);
        }
    }
    return unused;
}
void touch_range(void *at, size_t size) {
    static int n;
    if (!g_large || size < g_large || size > g_largest) return;
    int s = 0;
    while (s < SPANS && g_span[s].at != at) s++; // the same addresses again: counted together
    if (s == SPANS && (s = __atomic_fetch_add(&n, 1, __ATOMIC_RELAXED)) >= SPANS) return;
    fprintf(stderr, "[touch] block %d comes: %zu MiB at %p\n", s, size >> 20, at);
    g_span[s].at = at, __atomic_store_n(&g_span[s].size, size, __ATOMIC_RELEASE);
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
    g_large = getenv("BG3_TOUCH_WHO") ? (size_t)atoi(getenv("BG3_TOUCH_WHO")) << 20 : 0;
    const char *most = g_large ? strchr(getenv("BG3_TOUCH_WHO"), ':') : NULL;
    g_largest = most ? (size_t)atoi(most + 1) << 20 : SIZE_MAX;
    if ((!getenv("BG3_TOUCH") && !g_large) || !pieces_on()) return;
    g_from = pieces_from();
    g_state = mmap(NULL, UNITS, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    pthread_t t;
    pthread_create(&t, NULL, g_large ? watch_large : watch, NULL);
}
int touch_fault(void *at, uint64_t pc, uint64_t lr) {
    if (!g_state || !pieces_owns(at)) return 0;
    uint8_t *s = &g_state[unit(at)];
    if (__atomic_load_n(s, __ATOMIC_ACQUIRE) == NOTHING) return 0;
    if ((__atomic_load_n(s, __ATOMIC_ACQUIRE) & 3) == AWAY) __atomic_store_n(s, g_large ? TOUCHED | EVER : TOUCHED, __ATOMIC_RELEASE);
    if (g_large) who(at, pc, lr);
    return !mprotect((void *)((uintptr_t)at & ~(uintptr_t)(UNIT - 1)), UNIT, PROT_READ | PROT_WRITE);
}
void touch_all(const void *at, size_t size) {
    if ((!g_large && !__atomic_load_n(&g_watching, __ATOMIC_ACQUIRE)) || !size || !pieces_owns(at)) return;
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
