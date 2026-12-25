// BG3_PROFILE=<µs>, 1000 for example: looks that often at where each busy thread is, and every 20 s writes how often it was
// where, to profile.txt beside the log. tools/profile.py turns the places into names.
//
// Frames are kept apart by what they were like: usual ones; long ones in which the thread that draws waited for the graphics
// chip; and long ones in which it didn't, so that the processor was too slow. Places are 16 bytes each, as offsets: g for the
// game's translated code, h for the program itself, and x for the rest, which is not told apart.
#include "profile.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PLACES = 1 << 17, PENDING = 1 << 15, NAMES = 48, KINDS = 3 };
typedef struct { uint64_t place; uint32_t n[KINDS]; } Count; // place: which code << 56 | name << 48 | offset / 16; 0: free
static Count *g_count;
static uint64_t g_pending[PENDING], g_code, g_code_size, g_lost;
static uint32_t g_pending_n, g_frames[KINDS], g_samples[KINDS];
static double g_ms[KINDS];
static char g_name[NAMES][16];
static uint32_t g_names, g_ended, g_kind; // the frames that have ended, and what the last one was like
static double g_last_ms;

void bg3_profile_code(uint64_t start, uint64_t size) { g_code = start, g_code_size = size; }

static uint64_t name_of(const char *name) { // without the number at its end: workers count as one
    char s[16] = "";
    snprintf(s, sizeof s, "%s", name && *name ? name : "?");
    for (size_t n = strlen(s); n > 1 && ((s[n - 1] >= '0' && s[n - 1] <= '9') || s[n - 1] == '_'); n--) s[n - 1] = 0;
    for (uint32_t i = 0; i < g_names; i++) if (!strcmp(g_name[i], s)) return i;
    if (g_names == NAMES) return NAMES - 1;
    memcpy(g_name[g_names], s, sizeof s);
    return g_names++;
}
static void got(void *unused, const char *name, uint64_t pc) { // while no other thread is held
    (void)unused;
    const uint64_t program = os_program_start();
    uint64_t which = 'x', at = 0;
    if (pc - g_code < g_code_size) which = 'g', at = pc - g_code;
    else if (pc - program < 64 << 20) which = 'h', at = pc - program;
    if (g_pending_n < PENDING) g_pending[g_pending_n++] = which << 56 | name_of(name) << 48 | at >> 4;
    else g_lost++;
}
static void count(int kind) {
    for (uint32_t i = 0; i < g_pending_n; i++) {
        const uint64_t p = g_pending[i];
        uint32_t k = (uint32_t)((p ^ p >> 31) * 0xff51afd7ed558ccdull >> 40) % PLACES, tries = 0;
        while (g_count[k].place && g_count[k].place != p && ++tries < 256) k = (k + 1) % PLACES;
        if (tries == 256) { g_lost++; continue; }
        g_count[k].place = p, g_count[k].n[kind]++;
    }
    g_samples[kind] += g_pending_n, g_pending_n = 0;
}
static void write_all(void) {
    const char *dir = getenv("BG3_SHOT_DIR");
    char path[600];
    snprintf(path, sizeof path, "%s/profile.txt", dir ? dir : ".");
    FILE *f = fopen(path, "w");
    if (!f) return;
    static const char *const kinds[KINDS] = {"usual", "long, waiting for the graphics chip", "long, processor"};
    for (int k = 0; k < KINDS; k++) fprintf(f, "kind %d %u frames %.0f ms %u samples: %s\n", k, g_frames[k], g_ms[k], g_samples[k], kinds[k]);
    fprintf(f, "lost %llu\n", (unsigned long long)g_lost);
    for (uint32_t i = 0; i < g_names; i++) fprintf(f, "name %u %s\n", i, g_name[i]);
    for (uint32_t i = 0; i < PLACES; i++) {
        const Count *c = &g_count[i];
        if (c->place) fprintf(f, "%c %u %llx %u %u %u\n", (char)(c->place >> 56), (uint32_t)(c->place >> 48 & 255), (unsigned long long)(c->place & 0xffffffffffffull) << 4, c->n[0], c->n[1], c->n[2]);
    }
    fclose(f);
}
static void sampler(void *every) {
    const uint64_t pause = (uint64_t)(uintptr_t)every;
    const char *w = getenv("BG3_PROFILE_WRITE_S"); // for the test
    const uint64_t between = (w && atoi(w) > 0 ? (uint64_t)atoi(w) : 20) * 1000000000;
    uint32_t frame = 0;
    os_thread_name("profile");
    for (uint64_t written = os_monotonic_ns();;) {
        os_sleep_ns(pause);
        os_sample_threads(got, NULL);
        const uint32_t now = __atomic_load_n(&g_ended, __ATOMIC_ACQUIRE);
        if (now == frame) continue;
        frame = now;
        const uint32_t kind = __atomic_load_n(&g_kind, __ATOMIC_RELAXED);
        g_frames[kind]++, g_ms[kind] += g_last_ms;
        count((int)kind);
        if (os_monotonic_ns() - written < between) continue;
        write_all();
        written = os_monotonic_ns();
    }
}
void bg3_profile_frame(double ms, double submit_ms) {
    extern volatile uint64_t bg3_played_from; // pad.c: before that it would only see how the game loads
    static int state; // 0: not yet, 1: on, -1: off
    if (state < 0 || (!state && !bg3_played_from)) return;
    if (!state) {
        const char *e = getenv("BG3_PROFILE");
        const int us = e ? atoi(e) : 0;
        state = -1;
        if (us < 100 || !(g_count = calloc(PLACES, sizeof *g_count))) return;
        if (os_thread_start(sampler, (void *)(uintptr_t)(us * 1000ull), 0x10000)) return;
        state = 1;
        fprintf(stderr, "[profile] looks at the threads every %d us\n", us);
    }
    g_last_ms = ms;
    __atomic_store_n(&g_kind, ms < 38 ? 0u : submit_ms > ms / 4 ? 1u : 2u, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_ended, 1, __ATOMIC_RELEASE);
}
