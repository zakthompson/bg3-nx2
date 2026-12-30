// BG3_PROFILE=<µs>, 1000 for example: looks that often at where each busy thread is, and every 20 s writes how often it was
// where, to profile.txt beside the log. tools/profile.py turns the places into names.
//
// Frames are kept apart by what they were like: usual ones; long ones in which the thread that draws waited for the graphics
// chip; and long ones in which it didn't, so that the processor was too slow. Places are 16 bytes each, as offsets: g for the
// game's translated code, h for the program itself, and x for the rest, which is not told apart.
//
// It begins when somebody plays; with BG3_PROFILE_START=1 at the first picture, to see how the game starts.
//
// BG3_PROFILE_STACKS=1 also writes stacks.bin: for each place in the game, what on its stack looks like a return address into
// the game. tools/profile.py checks whether a call comes before it. Old addresses that nothing has overwritten are among them.
// With BG3_PROFILE_LONG=<ms>:<function>,... (systems.c, needs BG3_SYSTEMS=1) only those stay that are from a frame in which one of
// these systems took longer than that, and from the one before it, where it may have begun: for what happens only now and then.
// <ms>:frame, as the last or only one, stands for the whole frame and needs no BG3_SYSTEMS.
// GameThread is then also looked at while it waits, and of threads that are outside the game's code the return addresses into it are
// kept from their own stack (translated functions put them there, too): tools/profile.py --outside.
// BG3_PROFILE_OWN=1 as well: of threads that are in a call of the system own.bin gets the return addresses into the program itself, too, so that it shows
// which lock of ours or of the driver a thread waits for. A thread is seen once for each time it goes to sleep, however long it does.
// With BG3_AB=<name>:<seconds> each also tells the turn it is from, and tools/profile.py --sides compares both.
#include "profile.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PLACES = 1 << 17, PENDING = 1 << 15, NAMES = 48, KINDS = 3 };
typedef struct { uint64_t place; uint32_t n[KINDS]; } Count; // place: which code << 56 | name << 48 | offset / 16; 0: free
static Count *g_count;
static uint64_t g_pending[PENDING], g_code, g_code_size, g_lost;
static uint32_t *g_stacks; // each: how many addresses | kind << 8 | 1 << 10 in the off turns of BG3_AB | name << 16; offset in the code / 4; the addresses - 0x140000000
static uint32_t g_stacks_n, g_stacks_from; // those of the frame under way start at g_stacks_from
enum { STACKS = 8 << 20, DEPTH = 48 };
static uint32_t *g_own; // each: addresses in the program | addresses in the game's code << 8 | name << 16; where it is / 4; both kinds of addresses, as offsets / 4
static uint32_t g_own_n;
enum { OWN = 4 << 20, OWN_DEPTH = 24, PROGRAM = 64 << 20 };
extern uint64_t g_bg3_moved;
static double g_long_frame; // BG3_PROFILE_LONG=<ms>:frame; 0: none
static uint32_t g_only, g_keep, g_stacks_sure, g_kept; // g_only: BG3_PROFILE_LONG; those before g_stacks_sure stay for good; g_kept: frames
static uint32_t g_pending_n, g_frames[KINDS], g_samples[KINDS];
static double g_ms[KINDS], g_side_ms[2]; // the latter only while there is room for stacks
static uint32_t g_side_frames[2];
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
static void stack(const OsSample *s, uint32_t name, uint64_t at) {
    if (g_stacks_n + DEPTH + 2 > STACKS) return;
    uint32_t *to = g_stacks + g_stacks_n, n = 0;
    for (size_t i = 0; i < s->words && n < DEPTH; i++) {
        const uint64_t v = s->stack[i] - g_bg3_moved - 0x140000000;
        if (v - 0x2000000 < 0x5800000) to[2 + n++] = (uint32_t)v; // where the game's code is
    }
    to[0] = n | name << 16, to[1] = (uint32_t)(at >> 2);
    g_stacks_n += n + 2;
}
enum { OUTSIDE = 1 << 11, WAITS = 1 << 12 }; // marks of a stack
static void stack_outside(const OsSample *s, uint32_t name, uint64_t at) {
    if (g_stacks_n + DEPTH + 2 > STACKS) return;
    uint32_t *to = g_stacks + g_stacks_n, n = 0;
    for (size_t i = 0; i < s->words && n < DEPTH; i++)
        if (s->stack[i] - g_code < g_code_size) to[2 + n++] = (uint32_t)((s->stack[i] - g_code) >> 2);
    to[0] = n | OUTSIDE | (s->waits ? WAITS : 0) | name << 16, to[1] = (uint32_t)(at >> 2);
    g_stacks_n += n + 2;
}
static void stack_own(const OsSample *s, uint32_t name, uint64_t at) {
    if (g_own_n + 2 * OWN_DEPTH + 2 > OWN || (*(const uint32_t *)(uintptr_t)s->pc & 0xffe0001f) != 0xd4000001) return; // it stands at the svc while it is in the call (log 487)
    uint32_t *to = g_own + g_own_n, n[2] = {0};
    for (int game = 0; game < 2; game++)
        for (size_t i = 0; i < s->words && n[game] < OWN_DEPTH; i++) {
            const uint64_t v = s->stack[i] - (game ? g_code : os_program_start());
            if (v < (game ? g_code_size : PROGRAM) && !(v & 3)) to[2 + n[0] + n[1]] = (uint32_t)(v >> 2), n[game]++;
        }
    to[0] = n[0] | n[1] << 8 | name << 16, to[1] = (uint32_t)(at >> 2);
    g_own_n += n[0] + n[1] + 2;
}
static uint64_t which_stack(const OsSample *s) { return !g_stacks ? 0 : s->pc - g_code < g_code_size ? s->x4 : g_only ? s->sp : 0; }
static void got(void *unused, const OsSample *s) { // while no other thread is held
    (void)unused;
    const uint64_t pc = s->pc;
    const char *name = s->name;
    const uint64_t program = os_program_start();
    uint64_t which = 'x', at = 0;
    if (pc - g_code < g_code_size) which = 'g', at = pc - g_code;
    else if (pc - program < PROGRAM) which = 'h', at = pc - program;
    if (g_stacks && g_only && which != 'g') stack_outside(s, (uint32_t)name_of(name), at);
    if (g_own && which == 'h') stack_own(s, (uint32_t)name_of(name), at);
    if (s->waits) return;
    if (g_pending_n < PENDING) g_pending[g_pending_n++] = which << 56 | name_of(name) << 48 | at >> 4;
    else g_lost++;
    if (g_stacks && which == 'g') stack(s, (uint32_t)name_of(name), at);
}
void bg3_profile_keep(void) { __atomic_store_n(&g_keep, 1, __ATOMIC_RELEASE); } // from any thread, before the frame ends
// The stacks of the frame that has ended are those from g_stacks_from on.
static void end_stacks(int kind, int off) {
    const uint32_t start = g_stacks_from;
    for (uint32_t i = start; i < g_stacks_n; i += (g_stacks[i] & 255) + 2) g_stacks[i] |= (uint32_t)kind << 8 | (uint32_t)off << 10;
    if (!g_only || __atomic_exchange_n(&g_keep, 0, __ATOMIC_ACQUIRE)) g_kept++, g_stacks_sure = g_stacks_n;
    else { // the frame before this one goes, this one waits for the next
        memmove(g_stacks + g_stacks_sure, g_stacks + start, (g_stacks_n - start) * sizeof *g_stacks);
        g_stacks_n -= start - g_stacks_sure;
    }
    g_stacks_from = g_stacks_n;
}
static void count(int kind) {
    const int off = bg3_ab_side();
    if (g_stacks && g_stacks_n + DEPTH + 2 <= STACKS) g_side_frames[off]++, g_side_ms[off] += g_last_ms;
    if (g_stacks) end_stacks(kind, off);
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
    for (int s = 0; s < 2; s++) fprintf(f, "side %d %u frames %.0f ms\n", s, g_side_frames[s], g_side_ms[s]);
    fprintf(f, "lost %llu\n", (unsigned long long)g_lost);
    for (uint32_t i = 0; i < g_names; i++) fprintf(f, "name %u %s\n", i, g_name[i]);
    for (uint32_t i = 0; i < PLACES; i++) {
        const Count *c = &g_count[i];
        if (c->place) fprintf(f, "%c %u %llx %u %u %u\n", (char)(c->place >> 56), (uint32_t)(c->place >> 48 & 255), (unsigned long long)(c->place & 0xffffffffffffull) << 4, c->n[0], c->n[1], c->n[2]);
    }
    fclose(f);
    if (!g_stacks) return;
    snprintf(path, sizeof path, "%s/stacks.bin", dir ? dir : ".");
    if (!(f = fopen(path, "wb"))) return;
    fwrite(g_stacks, sizeof *g_stacks, g_stacks_sure, f);
    fclose(f);
    if (!g_own) return;
    snprintf(path, sizeof path, "%s/own.bin", dir ? dir : ".");
    if (!(f = fopen(path, "wb"))) return;
    fwrite(g_own, sizeof *g_own, g_own_n, f);
    fclose(f);
}
static void sampler(void *every) {
    const uint64_t pause = (uint64_t)(uintptr_t)every;
    const char *w = getenv("BG3_PROFILE_WRITE_S"); // for the test
    const uint64_t between = (w && atoi(w) > 0 ? (uint64_t)atoi(w) : 20) * 1000000000;
    uint32_t frame = 0;
    os_thread_name("profile");
    // With the others' priority it had its turn only when a core became free, and so missed much of what runs while all are busy.
    const int behind = os_thread_ahead();
    uint64_t rounds = 0, late = 0, latest = 0, took = 0;
    for (uint64_t written = os_monotonic_ns();;) {
        const uint64_t slept = os_monotonic_ns();
        os_sleep_ns(pause);
        const uint64_t woke = os_monotonic_ns(), over = woke - slept > pause ? woke - slept - pause : 0;
        os_sample_threads(g_only ? "GameThread" : NULL, which_stack, got, NULL);
        rounds++, late += over, took += os_monotonic_ns() - woke;
        if (over > latest) latest = over;
        const uint32_t now = __atomic_load_n(&g_ended, __ATOMIC_ACQUIRE);
        if (now == frame) continue;
        frame = now;
        const uint32_t kind = __atomic_load_n(&g_kind, __ATOMIC_RELAXED);
        g_frames[kind]++, g_ms[kind] += g_last_ms;
        count((int)kind);
        if (os_monotonic_ns() - written < between) continue;
        write_all();
        fprintf(stderr, "[profile] %llu rounds, %.3f ms late on average and %.2f at most, %.3f ms long%s\n", (unsigned long long)rounds, (double)late / 1e6 / (double)rounds,
                (double)latest / 1e6, (double)took / 1e6 / (double)rounds, behind ? "; couldn't get ahead of the other threads" : "");
        if (g_only) fprintf(stderr, "[profile] kept the stacks of %u frames, %u numbers\n", g_kept, g_stacks_sure);
        rounds = late = latest = took = 0;
        written = os_monotonic_ns();
    }
}
void bg3_profile_frame(double ms, double submit_ms) {
    extern volatile uint64_t bg3_played_from; // pad.c: before that it would only see how the game loads
    static int state; // 0: not yet, 1: on, -1: off
    if (state < 0 || (!state && !bg3_played_from && !getenv("BG3_PROFILE_START"))) return;
    if (!state) {
        const char *e = getenv("BG3_PROFILE");
        const int us = e ? atoi(e) : 0;
        state = -1;
        const char *stacks = getenv("BG3_PROFILE_STACKS");
        if (us < 100 || !(g_count = calloc(PLACES, sizeof *g_count))) return;
        if (stacks && atoi(stacks)) g_stacks = malloc(STACKS * sizeof *g_stacks);
        const char *only = getenv("BG3_PROFILE_LONG");
        g_only = only && *only;
        const char *own = getenv("BG3_PROFILE_OWN");
        if (own && atoi(own) && g_stacks && g_only) g_own = malloc(OWN * sizeof *g_own);
        const char *whole = only ? strstr(only, ":frame") : NULL;
        while (whole && whole > only && whole[-1] != ',') whole--;
        if (whole) g_long_frame = strtod(whole, NULL);
        if (os_thread_start(sampler, (void *)(uintptr_t)(us * 1000ull), 0x10000)) return;
        state = 1;
        fprintf(stderr, "[profile] looks at the threads every %d us; the program is at %llx, the game's code at %llx\n", us, (unsigned long long)os_program_start(), (unsigned long long)g_code);
    }
    if (g_long_frame > 0 && ms > g_long_frame) bg3_profile_keep();
    g_last_ms = ms;
    __atomic_store_n(&g_kind, ms < 38 ? 0u : submit_ms > ms / 4 ? 1u : 2u, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_ended, 1, __ATOMIC_RELEASE);
}
