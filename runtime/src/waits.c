// BG3_WAITS=1: what the game's main thread waits for while its world is shown. Every 300 frames of the world, one line with
//
//   computed   the processor time it used, without that of yields in a row
//   waited     in locks, signals, sleeps, for files and in the graphics driver; also yields in a row, from the first to the last
//   neither    what is left: it could have run but had no core, or it stood still in something that isn't measured here
//
// and then the ten waits that took longest, by where in the game they are. "After it had been woken" is from the moment when the
// other thread called to wake it until it ran again. BG3_WAITS=<name> measures another thread, `main` for example.
//
// The addresses are return addresses, the innermost first. The first is read from where the call left it. The others come from the
// game's own tables (unwind.c); the line says how many stacks could be followed to where their thread began, which a wrong step
// would hardly manage.
//
// BG3_WAITS=in:<function> measures one of the game's systems instead, 1422058f0 for example, on whichever thread it runs (with
// BG3_SYSTEMS=1). `computed` and `neither` say nothing then; the waits are per frame.
// Behind a waker's name is where it was in the game, if it called from there in a way that says so (`syscall` does).
#include "waits.h"
#include "unwind.h"
#include "../include/bg3_cpu.h"
#include "../../platform/os/waits.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { GROUPS = 1024, SHOWN = 8, LONGEST = 128, WAKERS = 8, WAKER = 80, EVERY = 300, TOP = 10, BUSY = 1 };
typedef struct { uint64_t chain[SHOWN]; int whole; } Place;
typedef struct {
    const char *kind;
    uint64_t chain[SHOWN], ns, late;
    uint32_t n, woke[WAKERS];
    char by[WAKERS][WAKER];
} Group;
extern volatile uint64_t bg3_world_frames, bg3_played_from;
const char *bg3_thread_name(void);

static char g_name[16];
static uint32_t g_taken; // by the first thread of that name
// All of this belongs to the thread that is measured.
static Group g_groups[GROUPS];
static uint64_t g_begin, g_cpu, g_frames, g_waited, g_late, g_spun, g_spun_cpu;
static uint32_t g_stacks, g_whole, g_lost;
static struct { int on; uint32_t n; uint64_t since, until, cpu0, cpu1; Place at; const char *kind; } g_spin;
static struct { int on; uint64_t since, cpu; } g_call; // between `begin` and `end`
// And these belong to whoever wakes it, too.
static uint32_t *g_word;
static uint64_t g_woken; // when; BUSY: g_waker is being written
static char g_waker[WAKER];

// The last call that said it may wait, of every thread: also to tell where a waker is.
static __thread Unwind t_from;
static __thread const char *t_kind;
static __thread uint64_t t_back;        // the return address on the game's stack and
static __thread const uint64_t *t_stub; // for a native call the stub's stack and
static __thread uint64_t t_stub_back;   // the return address there

static uint64_t g_system; // measured in place of a thread: runs once per frame, on one thread at a time
static __thread int t_in;
static int measured(void) {
    static __thread int is;
    if (g_system) return t_in;
    if (is || strcmp(bg3_thread_name(), g_name)) return is;
    return is = !__atomic_exchange_n(&g_taken, 1, __ATOMIC_ACQ_REL);
}
static void begin_again(uint64_t now) {
    memset(g_groups, 0, sizeof g_groups);
    g_begin = now, g_cpu = os_thread_cpu_ns(), g_frames = bg3_world_frames;
    g_waited = g_late = g_spun = g_spun_cpu = 0, g_stacks = g_whole = g_lost = 0;
}
static void report(uint64_t now) {
    const double frames = (double)(bg3_world_frames - g_frames), ms = 1e6 * frames;
    const double wall = (double)(now - g_begin) / ms, cpu = (double)(os_thread_cpu_ns() - g_cpu - g_spun_cpu) / ms, waited = (double)g_waited / ms;
    fprintf(stderr, "[waits] %.0f frames, %.2f ms each: %s computed %.2f, waited %.2f (yields %.2f of it; after it had been woken %.2f), neither %.2f; %u of %u stacks followed to their start%s\n",
            frames, wall, g_name, cpu, waited, (double)g_spun / ms, (double)g_late / ms, wall - cpu - waited, g_whole, g_stacks, g_lost ? "; too many places" : "");
    for (int i = 0; i < TOP; i++) {
        Group *g = &g_groups[0];
        for (int k = 1; k < GROUPS; k++) if (g_groups[k].ns > g->ns) g = &g_groups[k];
        if (!g->ns) break;
        char text[1200];
        int n = snprintf(text, sizeof text, "[waits] %6.3f ms, %.2f times, %.3f after it had been woken: %s at", (double)g->ns / ms, g->n / frames, (double)g->late / ms, g->kind);
        for (int k = 0; k < SHOWN && g->chain[k]; k++) n += snprintf(text + n, sizeof text - (size_t)n, " %llx", (unsigned long long)g->chain[k]);
        for (int k = 0; k < WAKERS && g->woke[k] && n < 1100; k++) n += snprintf(text + n, sizeof text - (size_t)n, "%s %s %u%%", k ? "," : "; woken by", g->by[k], g->woke[k] * 100 / g->n);
        fprintf(stderr, "%s\n", text);
        g->ns = 0;
    }
}
// Only while the call lasts: afterwards other calls use the same stack.
static Place place(void) {
    Unwind u = t_from;
    Place p = {0};
    if (u.sp < u.low || u.sp + 8 > u.high || u.sp & 7) return p;
    memcpy(&u.pc, (const void *)(uintptr_t)u.sp, 8), u.sp += 8;
    int n = 0;
    do {
        if (n < SHOWN && u.pc != BG3_RET_SENTINEL) p.chain[n] = u.pc - g_bg3_moved;
    } while (++n < LONGEST && u.pc != BG3_RET_SENTINEL && bg3_unwind(&u));
    p.whole = u.pc == BG3_RET_SENTINEL;
    return p;
}
static void add(const char *kind, const Place *at, uint64_t ns, uint64_t late, const char *by) {
    if (!g_begin) return;
    uint64_t hash = (uint64_t)(uintptr_t)kind;
    for (int k = 0; k < SHOWN; k++) hash = (hash ^ at->chain[k]) * 0x9e3779b97f4a7c15u;
    g_stacks++, g_whole += (uint32_t)at->whole, g_waited += ns, g_late += late;
    uint32_t i = (uint32_t)(hash >> 40) % GROUPS, tries = 0;
    while (g_groups[i].n && (g_groups[i].kind != kind || memcmp(g_groups[i].chain, at->chain, sizeof at->chain)))
        if (i = (i + 1) % GROUPS, ++tries == GROUPS) { g_lost++; return; }
    Group *g = &g_groups[i];
    g->kind = kind, memcpy(g->chain, at->chain, sizeof at->chain);
    g->n++, g->ns += ns, g->late += late;
    for (int k = 0; k < WAKERS && by && *by; k++) {
        if (!g->woke[k]) snprintf(g->by[k], sizeof g->by[k], "%s", by);
        else if (strcmp(g->by[k], by)) continue;
        g->woke[k]++;
        break;
    }
}
static void end_spin(void) {
    if (!g_spin.on) return;
    g_spin.on = 0;
    if (g_begin && g_spin.since >= g_begin) g_spun += g_spin.until - g_spin.since, g_spun_cpu += g_spin.cpu1 - g_spin.cpu0, add(g_spin.kind, &g_spin.at, g_spin.until - g_spin.since, 0, NULL);
}
// After every wait, when nothing is being measured.
static void frames(uint64_t now) {
    if (!bg3_played_from) return; // the world is also drawn behind the loading screen
    if (!g_begin) begin_again(now);
    else if (bg3_world_frames - g_frames >= EVERY) end_spin(), report(now), begin_again(os_monotonic_ns());
}
// Not every function that can wait says so: the port has locks of its own. Those must not be counted for the call before them, so
// this looks whether that one's return addresses are still in their places.
static const char *kind(void) {
    static const Unwind unknown;
    const int there = t_kind && t_from.sp >= t_from.low && t_from.sp + 8 <= t_from.high && *(const uint64_t *)(uintptr_t)t_from.sp == t_back
                      && (!t_stub || ((const char *)t_stub > (const char *)__builtin_frame_address(0) && t_stub[1] == t_stub_back));
    if (there) return t_kind;
    t_from = unknown;
    return "elsewhere in the port";
}
static int counts(void) { return measured() && !g_call.on; }

// "WT/High/WT 142d1b721 …": workers are not told apart by their numbers.
static void who(char *text) {
    int n = snprintf(text, WAKER, "%.15s", bg3_thread_name());
    while (n > 0 && ((text[n - 1] >= '0' && text[n - 1] <= '9') || text[n - 1] == '_')) text[--n] = 0;
    kind(); // forgets a call that is over
    const Place at = place();
    for (int k = 0; k < 5 && at.chain[k] && n < WAKER; k++) n += snprintf(text + n, (size_t)(WAKER - n), " %llx", (unsigned long long)at.chain[k]);
}
static int futex_wait(uint32_t *word, uint32_t expected, int64_t timeout_ns) {
    if (!counts()) return os_futex_wait(word, expected, timeout_ns);
    end_spin();
    __atomic_store_n(&g_woken, 0, __ATOMIC_RELAXED), __atomic_store_n(&g_word, word, __ATOMIC_SEQ_CST);
    const uint64_t t0 = os_monotonic_ns();
    const int r = os_futex_wait(word, expected, timeout_ns);
    const uint64_t t1 = os_monotonic_ns();
    __atomic_store_n(&g_word, NULL, __ATOMIC_SEQ_CST);
    const uint64_t woken = __atomic_load_n(&g_woken, __ATOMIC_ACQUIRE);
    char by[WAKER] = "";
    if (woken > BUSY) memcpy(by, g_waker, sizeof by);
    const int kept = errno; // whoever waited may still want to look at it
    const char *what = kind();
    const Place at = place();
    add(what, &at, t1 - t0, woken > t0 && woken < t1 ? t1 - woken : 0, by);
    frames(t1);
    errno = kept;
    return r;
}
static void futex_wake(uint32_t *word, int count) {
    if (__atomic_load_n(&g_word, __ATOMIC_SEQ_CST) == word) {
        uint64_t none = 0;
        if (__atomic_compare_exchange_n(&g_woken, &none, BUSY, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            who(g_waker);
            __atomic_store_n(&g_woken, os_monotonic_ns(), __ATOMIC_RELEASE);
        }
    }
    os_futex_wake(word, count);
}
static void slept(uint64_t ns) {
    if (!counts()) { os_sleep_ns(ns); return; }
    end_spin();
    const uint64_t t0 = os_monotonic_ns();
    os_sleep_ns(ns);
    const uint64_t t1 = os_monotonic_ns();
    const int kept = errno; // whoever waited may still want to look at it
    const char *what = kind();
    const Place at = place();
    add(what, &at, t1 - t0, 0, NULL);
    frames(t1);
    errno = kept;
}
static void spun(uint32_t row, uint64_t since) {
    if (!counts()) return;
    if (!row || !g_spin.on) {
        end_spin();
        frames(since);
        g_spin.on = 1, g_spin.n = 0, g_spin.since = since, g_spin.cpu0 = os_thread_cpu_ns(), g_spin.kind = kind(), g_spin.at = place();
    }
    g_spin.n++, g_spin.cpu1 = os_thread_cpu_ns(), g_spin.until = os_monotonic_ns();
}
static void stack_of(const char *what, uint64_t sp) {
    const Bg3ThreadState *ts = bg3_current_thread();
    t_kind = what;
    t_stub = NULL, t_from.sp = sp;
    t_from.low = ts ? (uint64_t)(uintptr_t)ts->stack_mem + 4096 : 0, t_from.high = ts ? (uint64_t)(uintptr_t)ts->stack_mem + ts->stack_size : 0;
    t_back = sp >= t_from.low && sp + 8 <= t_from.high ? *(const uint64_t *)(uintptr_t)sp : 0;
}
static void from_native(const char *what, const void *stub) {
    if (!counts()) return;
    const uint64_t *s = (const uint64_t *)stub; // trampolines.rs, emit_fast_sysv_wrapper: x29, x30, rbx, rsp, rbp, r12 to r15
    stack_of(what, s[3]);
    t_stub = s, t_stub_back = s[1];
    t_from.kept[UNWIND_RBX] = s[2], t_from.kept[UNWIND_RBP] = s[4];
    for (int i = 0; i < 4; i++) t_from.kept[UNWIND_R12 + i] = s[5 + i];
}
static void from_cpu(const char *what, const void *cpu) {
    if (measured() && g_call.on) return;
    const SeCpu *c = cpu;
    stack_of(what, c->r[R_RSP]);
    t_from.kept[UNWIND_RBX] = c->r[R_RBX], t_from.kept[UNWIND_RBP] = c->r[R_RBP];
    for (int i = 0; i < 4; i++) t_from.kept[UNWIND_R12 + i] = c->r[R_R12 + i];
}
static void begin(const char *what, const void *cpu) {
    if (!counts()) return;
    end_spin();
    from_cpu(what, cpu);
    g_call.on = 1, g_call.cpu = os_thread_cpu_ns(), g_call.since = os_monotonic_ns();
}
static void end(void) {
    if (!g_call.on || !measured()) return;
    const uint64_t now = os_monotonic_ns(), all = now - g_call.since, cpu = os_thread_cpu_ns() - g_call.cpu;
    const int kept = errno;
    const Place at = place();
    g_call.on = 0;
    add(t_kind, &at, all > cpu ? all - cpu : 0, 0, NULL);
    frames(now);
    errno = kept;
}
static void in_system(uint64_t run, int in) {
    if (!g_system || run != g_system) return;
    if (!in) end_spin(), frames(os_monotonic_ns());
    t_in = in;
}
void bg3_waits_start(void) {
    static const OsWaits all = {futex_wait, futex_wake, slept, spun, from_native, from_cpu, begin, end, in_system};
    const char *e = getenv("BG3_WAITS");
    if (!e || !*e || !strcmp(e, "0")) return;
    snprintf(g_name, sizeof g_name, "%s", strcmp(e, "1") ? e : "GameThread");
    if (!strncmp(e, "in:", 3)) g_system = strtoull(e + 3, NULL, 16);
    fprintf(stderr, "[waits] measures what %s waits for\n", g_name);
    os_waits = &all;
}
