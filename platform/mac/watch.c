// BG3_WATCH=<folder>: which memory the drawing of a frame uses that the update of the next one then changes.
//
// The game does the two one after the other. This finds out what would break if they ran at the same time: every now and then it
// watches one frame. While the frame is drawn, from GameThread's signal until it goes on, it notes who reads and writes what; and
// then, until GameThread's next signal, every use that touches the same memory, if one of the two writes. That is written to
// <folder>/watch-<n>.txt, one line for each pair of places in the game's code.
//
// The memory of the game's own allocator and its global variables lose their access rights for that time, so that each use ends in
// a fault. At first only pages are told apart: a page's first read and first write are noted, and then it is open. Those that both
// sides use are watched closely in the frames after it: they stay closed, and each instruction that faults is done here through a
// second address of the same memory. So it is known to 8 bytes. A watched frame can take a minute; the game's clock nearly stands still
// meanwhile.
//
//   BG3_WATCH_EVERY=<seconds>   from one watched frame to the next, 10 by itself
//   BG3_WATCH_PART=<n>          closely only every n-th of the pages in each, in turn: quicker, but it takes n of them to see all
//
// What it can't see: uses by the kernel, of the threads' stacks, of memory outside the game's allocator (what the graphics chip
// uses); what happens rarely, such as in fights or while loading; a few instructions (the page is opened and counted as lost), and on
// a page that is new to the list everything but the first use. Needs BG3_PIECES=1 and BG3_TURNS=1, which tells the jobs apart.
#include "watch.h"
#include "../os/os.h"
#include "../os/pieces.h"
#include "../../runtime/include/bg3_cpu.h"
#include "../../runtime/src/hold_first.h"
#include "../../runtime/src/overlap.h"
#include "../../runtime/src/turns.h"
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/ucontext.h>
#include <time.h>
#include <unistd.h>

extern uint64_t g_bg3_moved;
extern volatile uint64_t bg3_played_from;
const char *bg3_thread_name(void);

enum { UNIT = 0x4000, WORDS = UNIT / 8, RANGES = 2, PER = PIECE / UNIT };
// OPEN and WRITTEN: may be used. NEW: nothing noted yet, no access. READ: only reading. CLOSE: every use faults. The last two are
// for the update: pages that the drawing has read or written, but that aren't watched closely.
enum { OPEN, NEW, READ, WRITTEN, CLOSE, WAS_READ, WAS_WRITTEN };
enum { CLOSELY = 1, NEVER = 2 }; // in Range.close
typedef struct { uint64_t readers[WORDS], writers[WORDS]; uint32_t read[2][WORDS], write[2][WORDS], last[2][WORDS], us[2][WORDS]; } Close; // last, us: of the last read and the last write; a bit for each kind of job; the place of the first, also of the first late one
typedef struct { uint8_t *from, *alias; size_t units; uint8_t *mode, *close, *backed; Close **words; } Range;
static Range g_range[RANGES];
static const char *g_folder;
static int g_part = 1, g_turn;
static volatile int g_phase; // 0: nothing, 1: the drawing, 2: the update
static uint64_t g_faults[3], g_lost, g_stale, g_done[3];

static const Range *range_of(const void *at) {
    for (int i = 0; i < RANGES; i++) if (g_range[i].from && (const uint8_t *)at >= g_range[i].from && (size_t)((const uint8_t *)at - g_range[i].from) < g_range[i].units * UNIT) return &g_range[i];
    return NULL;
}
void *watch_way_in(const void *at) { // always, or a thread that sleeps on one address would be woken at the other
    const Range *r = range_of(at);
    return r ? r->alias + ((const uint8_t *)at - r->from) : (void *)(uintptr_t)at;
}

// ---- The clock: a watched frame takes far longer than any other, which would make people jump
static uint64_t g_slow_from, g_behind;
uint64_t watch_clock(uint64_t now) {
    for (;;) {
        const uint64_t from = __atomic_load_n(&g_slow_from, __ATOMIC_ACQUIRE), behind = __atomic_load_n(&g_behind, __ATOMIC_ACQUIRE);
        if (__atomic_load_n(&g_slow_from, __ATOMIC_ACQUIRE) != from) continue;
        return from && now > from ? from - behind + (now - from) / 256 : now - behind;
    }
}
static uint64_t real_now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
static void slow(int on) {
    const uint64_t now = real_now();
    if (on) { __atomic_store_n(&g_slow_from, now, __ATOMIC_RELEASE); return; }
    const uint64_t from = g_slow_from;
    __atomic_store_n(&g_behind, g_behind + (now - from) - (now - from) / 256, __ATOMIC_RELEASE); // for an instant others see an older time
    __atomic_store_n(&g_slow_from, 0, __ATOMIC_RELEASE);
}

// ---- Who
enum { CONTEXTS = 2048, KEYS = 1 << 18, PAIRS = 1 << 18, STACK = 7 };
enum { A_SYSTEM = 1, A_JOB, GAME_THREAD, A_THREAD, OTHER_LEVEL, DRAWS }; // the last two: a system of the game's server, the drawing's thread after it has opened all groups
typedef struct { uint64_t is; uint32_t order, first; char thread[16]; } Context; // order: when it began in the update, 1 first
typedef struct { uint32_t context, atomic; uint64_t pc, fn, off, back[STACK]; const char *import; } Key;
typedef struct { uint32_t by, first, kind, us; uint64_t readers, n, at; } Pair; // kind: 1 what was read is written, 2 what was written is read, 3 what was written is written, 4 as 1 but the drawing only read it; LATE: by the drawing when it only recorded
enum { LATE = 8, LAST_READ = 5, LAST_WRITTEN = 6 }; // the two others: what the update writes and the drawing read, or uses and the drawing wrote; with the drawing's last place instead of its first, and when that was (us)
#define EARLY ((uint64_t)1 << 55) // in a context: before the system at which BG3_OVERLAP lets GameThread wait
static uint64_t g_early, g_began[3];
static const uint64_t WAITS_AT = 0x143736e70; // ecl::CharacterManager
static Context g_contexts[CONTEXTS];
static uint32_t g_n_contexts = 1, g_n_keys = 1, g_n_pairs, g_order;
static Key *g_keys;
static Pair *g_pairs;
static int g_lock;
static uint64_t g_level; // the entities that GameThread updates
static __thread const uint8_t *t_system;
static __thread int t_system_depth, t_game;
static pthread_t g_draws; // the thread that draws, once it has opened all groups of this frame
static int g_late;        // the groups are done whose jobs read the level as it is (hold_first.c)
static unsigned char *g_reads[BG3_VIEW_READERS];
static int g_n_reads;
static void lock(void) { while (__atomic_exchange_n(&g_lock, 1, __ATOMIC_ACQUIRE)) sched_yield(); }
static void unlock(void) { __atomic_store_n(&g_lock, 0, __ATOMIC_RELEASE); }
static uint32_t mix(uint64_t v) { return (uint32_t)((v ^ v >> 29) * 0x9e3779b97f4a7c15u >> 36); }

static uint32_t context_of(uint64_t is) {
    for (uint32_t i = mix(is) % CONTEXTS, k = 0; k < CONTEXTS; k++, i = (i + 1) % CONTEXTS) {
        if (!i) continue;
        const uint64_t was = __atomic_load_n(&g_contexts[i].is, __ATOMIC_ACQUIRE);
        if (was == is) return i;
        if (was) continue;
        lock();
        if (!g_contexts[i].is) {
            snprintf(g_contexts[i].thread, sizeof g_contexts[i].thread, "%s", bg3_thread_name());
            g_contexts[i].first = g_n_contexts++;
            __atomic_store_n(&g_contexts[i].is, is, __ATOMIC_RELEASE);
        }
        const int mine = g_contexts[i].is == is;
        unlock();
        if (mine) return i;
    }
    return 0;
}
static uint32_t context(void) {
    int depth = 0;
    const uint64_t job = bg3_turns_job(&depth);
    if (t_system && depth <= t_system_depth) {
        const uint8_t *system = *(const uint8_t *const *)(const void *)((const uint8_t *)watch_way_in(t_system) + 0x20);
        const uint64_t kind = (uint64_t)(*(const uint64_t *)(const void *)((const uint8_t *)watch_way_in(t_system) + 0x28) == g_level ? A_SYSTEM : OTHER_LEVEL) << 56;
        if (!system) return context_of(kind); // the first of the graph
        return context_of(kind | g_early | (*(const uint64_t *)(const void *)((const uint8_t *)watch_way_in(system) + 0x18) - g_bg3_moved));
    }
    if (depth) return context_of((uint64_t)A_JOB << 56 | g_early | job);
    if (g_draws && pthread_equal(pthread_self(), g_draws) && g_phase == 1) return context_of((uint64_t)DRAWS << 56);
    if (t_game) return context_of((uint64_t)GAME_THREAD << 56 | g_early);
    uint64_t name = 0;
    for (const char *c = bg3_thread_name(); *c; c++) name = name * 31 + (uint8_t)*c;
    return context_of((uint64_t)A_THREAD << 56 | g_early | (name & 0xffffffffff));
}
static uint32_t key_of(uint32_t who, uint64_t pc, int atomic, const struct __darwin_arm_thread_state64 *s) {
    for (uint32_t i = mix(pc * 31 + who) % KEYS, k = 0; k < KEYS; k++, i = (i + 1) % KEYS) {
        if (!i) continue;
        Key *e = &g_keys[i];
        const uint64_t was = __atomic_load_n(&e->pc, __ATOMIC_ACQUIRE);
        if (was == pc && e->context == who) return i;
        if (was) continue;
        lock();
        if (!e->pc) {
            size_t off = 0;
            const uint64_t fn = w64_jit_lookup_host_pc(pc, &off);
            const Bg3ThreadState *ts = bg3_current_thread();
            uint64_t sp = fn ? s->__x[4] : ts ? ts->cpu.r[R_RSP] : 0;
            e->import = fn || !ts ? NULL : bg3_tramp_name(ts->cpu.rip);
            const uint64_t end = ts ? (uint64_t)(uintptr_t)ts->stack_mem + ts->stack_size : 0;
            if (ts && sp >= (uint64_t)(uintptr_t)ts->stack_mem)
                for (int found = 0, looked = 0; sp + 8 <= end && found < STACK && looked < 400; sp += 8, looked++) {
                    const uint64_t v = *(const uint64_t *)watch_way_in((const void *)(uintptr_t)sp);
                    uint8_t p[6];
                    if (!bg3_elf_read_code(v - 6, p, 6) || (p[1] != 0xe8 && p[4] != 0xff && p[3] != 0xff && p[0] != 0xff)) continue;
                    e->back[found++] = v - g_bg3_moved;
                }
            e->fn = fn, e->off = off, e->context = who, e->atomic = (uint32_t)atomic, g_n_keys++;
            __atomic_store_n(&e->pc, pc, __ATOMIC_RELEASE);
        }
        const int mine = e->pc == pc && e->context == who;
        unlock();
        if (mine) return i;
    }
    return 0;
}
static void pair(uint32_t by, uint32_t first, uint32_t kind, uint64_t readers, uint64_t at, uint32_t us) {
    for (uint32_t i = mix((uint64_t)by << 22 ^ (uint64_t)first << 4 ^ kind) % PAIRS, k = 0; k < PAIRS;) {
        Pair *p = &g_pairs[i];
        const uint64_t was = __atomic_load_n(&p->n, __ATOMIC_ACQUIRE);
        if (was && p->by == by && p->first == first && p->kind == kind) {
            __atomic_fetch_add(&p->n, 1, __ATOMIC_RELAXED), __atomic_fetch_or(&p->readers, readers, __ATOMIC_RELAXED);
            for (uint32_t was = p->us; was < us && !__atomic_compare_exchange_n(&p->us, &was, us, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED);) {}
            return;
        }
        if (was) { k++, i = (i + 1) % PAIRS; continue; }
        lock();
        const int mine = !p->n;
        if (mine) p->by = by, p->first = first, p->kind = kind, p->readers = readers, p->at = at, p->us = us, g_n_pairs++, __atomic_store_n(&p->n, 1, __ATOMIC_RELEASE);
        unlock();
        if (mine) return; // else look at it again
    }
}

// ---- Doing an instruction at the other address
typedef struct { uint64_t base, t, t2, s, s1; } Gpr;
typedef struct { uint32_t is; uint16_t size; uint8_t kind, simd, rt, rt2, rs, rs1, reads, writes, atomic; void (*code)(Gpr *); } Insn; // rt…: 32 if there is none
enum { UNKNOWN, NORMAL, ZERO, HOLDS, STORES }; // ZERO: DC ZVA; the last two: exclusive ones
enum { INSNS = 65536, STUB = 64 };
static Insn g_insns[INSNS];
static uint8_t *g_stubs;
static size_t g_stubs_at;

static void decode(Insn *i, uint32_t w, uint32_t *instead) {
    const uint32_t size = w >> 30, v = w >> 26 & 1, rn = w >> 5 & 31, rt = w & 31, rt2 = w >> 10 & 31, rs = w >> 16 & 31, load = w >> 22 & 1;
    uint32_t to = w;
    *i = (Insn){.is = w, .rt = 32, .rt2 = 32, .rs = 32, .rs1 = 32, .simd = (uint8_t)v, .kind = NORMAL};
    if ((w & 0xffffffe0) == 0xd50b7420) { i->kind = ZERO, i->rt = (uint8_t)rt, i->size = 64, i->writes = 1; return; }
#define NAME(field, reg, shift, as) do { if ((reg) != 31) i->field = (uint8_t)(reg), to = (to & ~(31u << (shift))) | (uint32_t)(as) << (shift); } while (0)
    if ((w >> 24 & 0x3f) == 0x08) { // ordered, exclusive, compare and swap
        const uint32_t o2 = w >> 23 & 1, o1 = w >> 21 & 1;
        i->atomic = 1, i->size = (uint16_t)(1u << size);
        if (!o2 && !o1 && rn != 31) { // here the store compares instead with what was loaded, which is as good
            i->kind = load ? HOLDS : STORES, i->reads = (uint8_t)load, i->writes = (uint8_t)!load, i->rt = (uint8_t)rt, i->rs = (uint8_t)rs;
            return;
        }
        if (!o2 && !(o1 && size < 2 && rt2 == 31)) { i->kind = UNKNOWN; return; }
        if (o2 && !o1) i->reads = (uint8_t)load, i->writes = (uint8_t)!load;
        else {
            i->reads = i->writes = 1;
            if (!o2) { // two at once; their registers are even
                if (rt >= 30 || rs >= 30) { i->kind = UNKNOWN; return; }
                i->size = (uint16_t)(8u << (size & 1)), i->rt2 = (uint8_t)(rt + 1), i->rs1 = (uint8_t)(rs + 1);
            }
            NAME(rs, rs, 16, 12);
        }
        NAME(rt, rt, 0, 10);
    } else if ((w >> 27 & 7) == 5) { // pairs
        i->size = (uint16_t)(v ? 8u << size : (w >> 31 ? 16u : 8u));
        i->reads = (uint8_t)load, i->writes = (uint8_t)!load;
        if (!v) { NAME(rt, rt, 0, 10); NAME(rt2, rt2, 10, 11); }
    } else if ((w >> 24 & 0x3f) == 0x19 || (w >> 27 & 7) == 7) {
        const uint32_t opc = w >> 22 & 3;
        const int offset = (w >> 24 & 0x3f) != 0x19 && !(w >> 24 & 1) && (w >> 21 & 1);
        if ((w >> 27 & 7) == 7 && (w >> 24 & 2)) { i->kind = UNKNOWN; return; }
        i->size = (uint16_t)(v && opc & 2 ? 16u : 1u << size);
        i->reads = v ? opc & 1 : opc != 0, i->writes = !i->reads;
        if (offset && (w >> 10 & 3) == 0) i->reads = i->writes = 1, i->atomic = 1, i->size = (uint16_t)(1u << size); // LDADD and the like
        else if (offset && (w >> 10 & 3) != 2) { i->kind = UNKNOWN; return; }
        if (offset && (w >> 10 & 3) == 0 && (w >> 12 & 15) == 12) i->writes = 0; // LDAPR
        if (offset) NAME(rs, rs, 16, 12);
        if (!v) NAME(rt, rt, 0, 10);
    } else if ((w >> 25 & 0x1f) == 0x06 && !(w >> 31)) { // whole vectors, or a lane of each
        const uint32_t q = w >> 30 & 1, op = w >> 12 & 15;
        i->simd = 1, i->reads = (uint8_t)load, i->writes = (uint8_t)!load;
        if (!(w >> 24 & 1)) i->size = (uint16_t)((q ? 16 : 8) * (op == 7 ? 1 : op == 10 || op == 8 ? 2 : op == 6 || op == 4 ? 3 : 4));
        else {
            const uint32_t many = 1 + (w >> 21 & 1) + 2 * (w >> 13 & 1), scale = w >> 14 & 3;
            i->size = (uint16_t)(many * (scale == 3 ? 1u << (w >> 10 & 3) : scale == 2 ? (w >> 10 & 1 ? 8u : 4u) : 1u << scale));
        }
        if (w >> 23 & 1) NAME(rs, rs, 16, 12);
    } else { i->kind = UNKNOWN; return; }
    if (rn == 31) { i->kind = UNKNOWN; return; }
    *instead = (to & ~(31u << 5)) | 9u << 5;
}
static const Insn *insn_of(uint32_t w) {
    for (uint32_t i = mix(w) % INSNS, k = 0; k < INSNS;) {
        Insn *e = &g_insns[i];
        const uint32_t was = __atomic_load_n(&e->is, __ATOMIC_ACQUIRE);
        if (was == w) return e;
        if (was) { k++, i = (i + 1) % INSNS; continue; }
        lock();
        if (!e->is) {
            Insn n;
            uint32_t instead = 0;
            decode(&n, w, &instead);
            if (n.kind == NORMAL) {
                uint32_t *code = (uint32_t *)(void *)(g_stubs + g_stubs_at);
                if (g_stubs_at + STUB > INSNS * (size_t)STUB) n.kind = UNKNOWN;
                else {
                    g_stubs_at += STUB;
                    const uint32_t all[] = {0xaa0003ee /* mov x14, x0 */, 0xf94001c9 /* ldr x9, [x14] */, 0xa940adca /* ldp x10, x11, [x14, #8] */, 0xa941b5cc /* ldp x12, x13, [x14, #24] */, instead,
                                            0xf90001c9 /* str x9, [x14] */, 0xa900adca /* stp x10, x11, [x14, #8] */, 0xa901b5cc /* stp x12, x13, [x14, #24] */, 0xd65f03c0 /* ret */};
                    pthread_jit_write_protect_np(0), memcpy(code, all, sizeof all), pthread_jit_write_protect_np(1);
                    sys_icache_invalidate(code, sizeof all);
                    n.code = (void (*)(Gpr *))(void *)code;
                }
            }
            n.is = 0, *e = n;
            __atomic_store_n(&e->is, w, __ATOMIC_RELEASE);
        }
        unlock(); // and look at it again
    }
    return NULL;
}
static void run_simd(const Insn *i, Gpr *g, void *q) {
    register void *code __asm__("x15") = (void *)(uintptr_t)i->code;
    register Gpr *x0 __asm__("x0") = g;
    register void *all __asm__("x20") = q;
    __asm__ volatile("ldp q0, q1, [x20]\n ldp q2, q3, [x20, #32]\n ldp q4, q5, [x20, #64]\n ldp q6, q7, [x20, #96]\n ldp q8, q9, [x20, #128]\n ldp q10, q11, [x20, #160]\n"
                     "ldp q12, q13, [x20, #192]\n ldp q14, q15, [x20, #224]\n ldp q16, q17, [x20, #256]\n ldp q18, q19, [x20, #288]\n ldp q20, q21, [x20, #320]\n"
                     "ldp q22, q23, [x20, #352]\n ldp q24, q25, [x20, #384]\n ldp q26, q27, [x20, #416]\n ldp q28, q29, [x20, #448]\n ldp q30, q31, [x20, #480]\n"
                     "blr x15\n"
                     "stp q0, q1, [x20]\n stp q2, q3, [x20, #32]\n stp q4, q5, [x20, #64]\n stp q6, q7, [x20, #96]\n stp q8, q9, [x20, #128]\n stp q10, q11, [x20, #160]\n"
                     "stp q12, q13, [x20, #192]\n stp q14, q15, [x20, #224]\n stp q16, q17, [x20, #256]\n stp q18, q19, [x20, #288]\n stp q20, q21, [x20, #320]\n"
                     "stp q22, q23, [x20, #352]\n stp q24, q25, [x20, #384]\n stp q26, q27, [x20, #416]\n stp q28, q29, [x20, #448]\n stp q30, q31, [x20, #480]\n"
                     : "+r"(x0), "+r"(code) : "r"(all)
                     : "memory", "cc", "x9", "x10", "x11", "x12", "x13", "x14", "x30", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15",
                       "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31");
}
static uint64_t *reg(struct __darwin_arm_thread_state64 *s, uint32_t n) { return (uint64_t *)(void *)s + n; } // 29 and 30 come right behind the others
static void do_it(const Insn *i, struct __darwin_mcontext64 *m, int64_t away) {
    struct __darwin_arm_thread_state64 *s = &m->__ss;
    if (i->kind == HOLDS || i->kind == STORES) {
        static __thread uint64_t held;
        const uint64_t address = *reg(s, i->is >> 5 & 31) + (uint64_t)away;
        uint64_t with = i->rt < 31 ? *reg(s, i->rt) : 0;
        int done = 0;
#define EXCLUSIVE(type) do { type *p = (type *)(uintptr_t)address, was = (type)held;                          \
        if (i->kind == HOLDS) held = __atomic_load_n(p, __ATOMIC_SEQ_CST);                                    \
        else done = __atomic_compare_exchange_n(p, &was, (type)with, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); } while (0)
        switch (i->size) {
        case 1: EXCLUSIVE(uint8_t); break;
        case 2: EXCLUSIVE(uint16_t); break;
        case 4: EXCLUSIVE(uint32_t); break;
        default: EXCLUSIVE(uint64_t);
        }
        if (i->kind == HOLDS ? i->rt < 31 : i->rs < 31) *reg(s, i->kind == HOLDS ? i->rt : i->rs) = i->kind == HOLDS ? held : (uint64_t)!done;
    } else if (i->kind == ZERO) memset((void *)(((uintptr_t)(i->rt < 31 ? *reg(s, i->rt) : 0) & ~(uintptr_t)63) + (uint64_t)away), 0, 64);
    else {
        uint64_t *base = reg(s, i->is >> 5 & 31);
#define GET(r) ((r) < 31 ? *reg(s, r) : 0)
        Gpr g = {*base + (uint64_t)away, GET(i->rt), GET(i->rt2), GET(i->rs), GET(i->rs1)};
        const Gpr was = g;
        if (i->simd) run_simd(i, &g, &m->__ns);
        else i->code(&g);
        if (g.base != was.base) *base = g.base - (uint64_t)away;
        if (i->rt < 31 && g.t != was.t) *reg(s, i->rt) = g.t;
        if (i->rt2 < 31 && g.t2 != was.t2) *reg(s, i->rt2) = g.t2;
        if (i->rs < 31 && g.s != was.s) *reg(s, i->rs) = g.s;
        if (i->rs1 < 31 && g.s1 != was.s1) *reg(s, i->rs1) = g.s1;
    }
    __darwin_arm_thread_state64_set_pc_fptr(*s, (void *)(__darwin_arm_thread_state64_get_pc(*s) + 4));
}

// ---- The faults
static void allow(const Range *r, size_t unit, int prot) { mprotect(r->from + unit * UNIT, UNIT, prot); }
static uint64_t bit_of(uint32_t who) { const uint32_t n = g_contexts[who].first - 1; return 1ull << (n < 63 ? n : 63); } // the first are those of the drawing
// Whether a use by the drawing counts as late: all jobs that read the level are done, or this is one that comes after them.
static int is_late(uint32_t who) {
    static const uint64_t early[] = {0x1424e8540, 0x1423da7e0, 0x142251450, 0x1423970d0, 0x142608e70, 0x142594220, 0x1425f23c0, 0x142bc3a70, 0x1428a16e0, 0x142580330, 0x142930ff0, 0x142928e20, 0x142927960,
                                     0x1425725d0, 0x142579ae0, 0x142490ff0};
    static const uint64_t late[] = {0x1423a1cb0, 0x1423a7860, 0x1423aae30, 0x1423adf20, 0x1423afde0, 0x1423b0ab0, 0x1423d8f60, 0x142450da0, 0x142450db0, 0x1424d4b00, 0x1425755d0, 0x14257e2c0, 0x14258a420,
                                    0x14259a630, 0x14259cee0, 0x14259e2d0, 0x1425ec4a0, 0x1425f4960, 0x1425fc8d0, 0x142884800, 0x143137320};
    const uint64_t is = g_contexts[who].is;
    if (is >> 56 == DRAWS) return 1;
    if (is >> 56 == A_JOB) {
        for (size_t i = 0; i < sizeof early / sizeof *early; i++) if ((is & 0xffffffffffffff) == early[i]) return 0;
        for (size_t i = 0; i < sizeof late / sizeof *late; i++) if ((is & 0xffffffffffffff) == late[i]) return 1;
    }
    if (!g_late && g_n_reads > 0) {
        int done = 1;
        for (int i = 0; i < g_n_reads; i++) done &= __atomic_load_n((const uint32_t *)watch_way_in(g_reads[i] + 4), __ATOMIC_ACQUIRE) >> 4 & 1;
        if (done) g_late = 1;
    }
    return g_late;
}
static void note(const Range *r, uint64_t at, const Insn *i, uint32_t key) {
    Close *c = r->words[(at - (uint64_t)(uintptr_t)r->from) / UNIT];
    if (!c) return;
    const uint32_t from = (uint32_t)(at % UNIT / 8), to = (uint32_t)((at % UNIT + i->size - 1) / 8);
    const uint64_t bit = bit_of(g_keys[key].context);
    const int late = g_phase == 1 && is_late(g_keys[key].context);
    const uint32_t us = g_phase == 1 ? (uint32_t)((real_now() - g_began[1]) / 1000) : 0;
    for (uint32_t w = from; w <= to && w < WORDS; w++) {
        if (g_phase == 1) {
            if (i->reads) { c->last[0][w] = key, c->us[0][w] = us; if (!c->read[late][w]) c->read[late][w] = key; if (!(c->readers[w] & bit)) __atomic_fetch_or(&c->readers[w], bit, __ATOMIC_RELAXED); }
            if (i->writes) { c->last[1][w] = key, c->us[1][w] = us; if (!c->write[late][w]) c->write[late][w] = key; if (!(c->writers[w] & bit)) __atomic_fetch_or(&c->writers[w], bit, __ATOMIC_RELAXED); }
            continue;
        }
        const uint64_t word = (at & ~(uint64_t)7) + (w - from) * 8;
        if (i->writes && c->last[0][w]) pair(key, c->last[0][w], LAST_READ, c->readers[w], word, c->us[0][w]);
        if (c->last[1][w]) pair(key, c->last[1][w], LAST_WRITTEN, c->writers[w], word, c->us[1][w]);
        if (i->writes) c->last[0][w] = c->last[1][w] = 0;
        for (int l = 0; l < 2; l++) {
            if (i->writes && c->read[l][w]) pair(key, c->read[l][w], (c->write[0][w] || c->write[1][w] ? 1 : 4) | (l ? LATE : 0), c->readers[w], word, 0);
            if (c->write[l][w]) pair(key, c->write[l][w], (i->writes ? 3 : 2) | (l ? LATE : 0), c->writers[w], word, 0);
            if (i->writes) c->read[l][w] = c->write[l][w] = 0; // from here on it is the update's own
        }
    }
}
int watch_fault(siginfo_t *si, void *context_) {
    static __thread uint64_t last;
    static __thread int again;
    const Range *r = range_of(si->si_addr);
    if (!r) return 0;
    struct __darwin_mcontext64 *m = ((ucontext_t *)context_)->uc_mcontext;
    const uint64_t at = (uint64_t)(uintptr_t)si->si_addr, pc = (uint64_t)__darwin_arm_thread_state64_get_pc(m->__ss);
    const size_t unit = (at - (uint64_t)(uintptr_t)r->from) / UNIT;
    if (r->backed && !r->backed[unit / PER]) return 0;
    const int writes = m->__es.__esr >> 6 & 1, mode = __atomic_load_n(&r->mode[unit], __ATOMIC_ACQUIRE), phase = g_phase;
    __atomic_fetch_add(&g_faults[phase], 1, __ATOMIC_RELAXED);
    again = last == at + pc ? again + 1 : 0, last = at + pc;
    const Bg3ThreadState *ts = bg3_current_thread();
    if (ts && at - (uint64_t)(uintptr_t)ts->stack_mem < ts->stack_size) { // the first thread's stack is large enough to be in here. That is its own
        r->close[unit] = NEVER;
        __atomic_store_n(&r->mode[unit], OPEN, __ATOMIC_RELEASE);
        allow(r, unit, PROT_READ | PROT_WRITE);
        return 1;
    }
    switch (mode) {
    case NEW: case READ:
        __atomic_store_n(&r->mode[unit], writes ? WRITTEN : READ, __ATOMIC_RELEASE);
        allow(r, unit, writes ? PROT_READ | PROT_WRITE : PROT_READ);
        return 1;
    case WAS_READ: case WAS_WRITTEN:
        if (!r->close[unit]) r->close[unit] = CLOSELY;
        __atomic_store_n(&r->mode[unit], OPEN, __ATOMIC_RELEASE);
        allow(r, unit, PROT_READ | PROT_WRITE);
        return 1;
    case CLOSE: {
        const Insn *i = insn_of(*(const uint32_t *)(uintptr_t)pc);
        if (i && i->kind != UNKNOWN) {
            const uint32_t who = context();
            if (phase == 2 && !g_contexts[who].order) g_contexts[who].order = g_order; // a job: with the systems that ran then
            note(r, i->kind == ZERO ? at & ~(uint64_t)63 : at, i, key_of(who, pc, i->atomic, &m->__ss));
            do_it(i, m, r->alias - r->from);
            return 1;
        }
        const uint64_t n = __atomic_fetch_add(&g_lost, 1, __ATOMIC_RELAXED);
        if (n < 20) fprintf(stderr, "[watch] can't do %08x\n", *(const uint32_t *)(uintptr_t)pc);
        __atomic_store_n(&r->mode[unit], OPEN, __ATOMIC_RELEASE);
        break;
    }
    default: __atomic_fetch_add(&g_stale, 1, __ATOMIC_RELAXED); // another thread has just opened it, or the frame is over
    }
    if (again > 100000) return 0;
    allow(r, unit, PROT_READ | PROT_WRITE);
    return 1;
}

// ---- The phases, on GameThread
static void protect_runs(const Range *r, size_t from, size_t n) { // by the mode of each
    static const int prot[] = {[OPEN] = PROT_READ | PROT_WRITE, [NEW] = PROT_NONE, [READ] = PROT_READ, [WRITTEN] = PROT_READ | PROT_WRITE, [CLOSE] = PROT_NONE, [WAS_READ] = PROT_READ, [WAS_WRITTEN] = PROT_NONE};
    for (size_t a = from, b; a < from + n; a = b) {
        const int as = prot[r->mode[a]];
        for (b = a + 1; b < from + n && prot[r->mode[b]] == as; b++) {}
        mprotect(r->from + a * UNIT, (b - a) * UNIT, as);
    }
}
static size_t g_closely, g_was_read, g_was_written;
static void close_units(const Range *r, size_t from, size_t n) {
    for (size_t u = from; u < from + n; u++) {
        if (r->close[u] == CLOSELY && !r->words[u]) r->words[u] = mmap(NULL, sizeof(Close), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (!r->close[u]) __atomic_store_n(&r->mode[u], NEW, __ATOMIC_RELEASE);
        else if (r->close[u] == CLOSELY && u % (size_t)g_part == (size_t)(g_turn % g_part)) memset(r->words[u], 0, sizeof(Close)), g_closely++, __atomic_store_n(&r->mode[u], CLOSE, __ATOMIC_RELEASE);
        else __atomic_store_n(&r->mode[u], OPEN, __ATOMIC_RELEASE);
    }
    protect_runs(r, from, n);
}
static void now_update(const Range *r, size_t from, size_t n) {
    for (size_t u = from; u < from + n; u++) {
        const int m = r->mode[u];
        if (m == CLOSE) continue;
        g_was_read += m == READ, g_was_written += m == WRITTEN;
        __atomic_store_n(&r->mode[u], m == READ ? WAS_READ : m == WRITTEN ? WAS_WRITTEN : OPEN, __ATOMIC_RELEASE);
    }
    protect_runs(r, from, n);
}
static void open_units(const Range *r, size_t from, size_t n) {
    for (size_t u = from; u < from + n; u++) __atomic_store_n(&r->mode[u], OPEN, __ATOMIC_RELEASE);
    protect_runs(r, from, n);
}
typedef void (*Units)(const Range *, size_t, size_t);
static void one_piece(void *at, void *with) { (*(Units *)with)(&g_range[0], (size_t)((uint8_t *)at - g_range[0].from) / UNIT, PER); }
static void all(Units what) {
    pieces_each(one_piece, &what);
    if (g_range[1].from) what(&g_range[1], 0, g_range[1].units);
}
static void who_line(FILE *f, uint32_t who) {
    const Context *c = &g_contexts[who];
    const uint64_t is = c->is & (EARLY - 1);
    if (c->is & EARLY) fprintf(f, "early-");
    switch (c->is >> 56) {
    case A_SYSTEM: case OTHER_LEVEL: fprintf(f, c->is >> 56 == A_SYSTEM ? "system:%llx" : "server:%llx", (unsigned long long)is); break;
    case A_JOB: fprintf(f, "job:%llx", (unsigned long long)is); break;
    case GAME_THREAD: fprintf(f, "GameThread"); break;
    case DRAWS: fprintf(f, "drawing"); break;
    default: fprintf(f, "thread:%s", c->thread);
    }
}
static void key_line(FILE *f, uint32_t key) {
    const Key *k = &g_keys[key];
    who_line(f, k->context);
    if (k->fn) fprintf(f, " %llx+%llx", (unsigned long long)(k->fn - g_bg3_moved), (unsigned long long)k->off);
    else fprintf(f, " %s", k->import ? k->import : "host");
    fprintf(f, "%s", k->atomic ? " atomic" : " -");
    for (int i = 0; i < STACK; i++) fprintf(f, "%c%llx", i ? ',' : ' ', (unsigned long long)k->back[i]);
}
static void write_down(int n) {
    char path[600];
    snprintf(path, sizeof path, "%s/watch-%d.txt", g_folder, n);
    FILE *f = fopen(path, "w");
    if (!f) return;
    // who <bit> <order in the update> <who>
    for (uint32_t i = 1; i < CONTEXTS; i++) if (g_contexts[i].is) fprintf(f, "who\t%u\t%u\t", g_contexts[i].first - 1, g_contexts[i].order), who_line(f, i), fputc('\n', f);
    // last <kind> <times> <an address> <bits> <the update's place> <the drawing's last place> <when that was at the latest, of 1000 of the drawing>
    // use <kind> <times> <an address> <bits of all who used it before> <the update's place> <the drawing's first place>
    for (uint32_t i = 0; i < PAIRS; i++) {
        const Pair *p = &g_pairs[i];
        if (!p->n) continue;
        fprintf(f, "%s\t%u\t%llu\t%llx\t%llx\t", (p->kind & 7) >= LAST_READ ? "last" : "use", p->kind, (unsigned long long)p->n, (unsigned long long)p->at, (unsigned long long)p->readers);
        key_line(f, p->by), fputc('\t', f), key_line(f, p->first);
        if ((p->kind & 7) >= LAST_READ) fprintf(f, "\t%llu", g_done[1] ? (unsigned long long)p->us * 1000000 / g_done[1] : 0);
        fputc('\n', f);
    }
    fclose(f);
}
static void at_place(int what, const void *of) {
    static uint64_t next;
    static int n, every;
    if (what == OVERLAP_SYSTEM || what == OVERLAP_SYSTEM_ENDS) {
        static __thread struct { const uint8_t *system; int depth; } before[32];
        static __thread int deep;
        if (what == OVERLAP_SYSTEM) {
            if (deep < 32) before[deep].system = t_system, before[deep].depth = t_system_depth;
            deep++, t_system = of, bg3_turns_job(&t_system_depth);
            if (g_phase == 2) {
                const uint8_t *system = *(const uint8_t *const *)(const void *)((const uint8_t *)of + 0x20);
                if (system && *(const uint64_t *)(const void *)(system + 0x18) - g_bg3_moved == WAITS_AT) __atomic_store_n(&g_early, 0, __ATOMIC_RELEASE);
                Context *c = &g_contexts[context()];
                if (!c->order) c->order = __atomic_add_fetch(&g_order, 1, __ATOMIC_ACQ_REL);
            }
        } else if (deep && --deep < 32) t_system = before[deep].system, t_system_depth = before[deep].depth;
        return;
    }
    if (what == OVERLAP_HELD) { __atomic_store_n(&g_early, 0, __ATOMIC_RELEASE); return; }
    if (what == OVERLAP_OPENS) {
        if (g_phase == 1) g_n_reads = bg3_view_readers(g_reads), __atomic_thread_fence(__ATOMIC_SEQ_CST), g_draws = pthread_self();
        return;
    }
    t_game = 1;
    const uint64_t now = real_now();
    if (what == OVERLAP_SIGNALS) {
        if (g_phase == 2) {
            g_phase = 0, g_early = 0;
            all(open_units), slow(0);
            g_done[2] = now - g_began[2];
            fprintf(stderr, "[watch] %d: %zu units closely, %zu others read and %zu written; drawing %.1f s, %llu faults; update %.1f s, %llu faults; %u places, %u pairs, %llu lost, %llu stale\n", n, g_closely, g_was_read,
                    g_was_written, (double)g_done[1] / 1e9, (unsigned long long)g_faults[1], (double)g_done[2] / 1e9, (unsigned long long)g_faults[2], g_n_keys, g_n_pairs, (unsigned long long)g_lost, (unsigned long long)g_stale);
            write_down(n++), g_turn++, next = real_now() + (uint64_t)every * 1000000000;
            return;
        }
        if (!bg3_played_from) return;
        if (!next) every = getenv("BG3_WATCH_EVERY") ? atoi(getenv("BG3_WATCH_EVERY")) : 10, next = now + (uint64_t)every * 1000000000;
        if (now < next) return;
        memset(g_contexts, 0, sizeof g_contexts), memset(g_keys, 0, KEYS * sizeof *g_keys), memset(g_pairs, 0, PAIRS * sizeof *g_pairs);
        g_draws = 0, g_n_reads = g_late = 0, g_n_contexts = g_n_keys = 1, g_n_pairs = g_order = 0, g_lost = g_stale = g_faults[1] = g_faults[2] = 0, g_closely = g_was_read = g_was_written = 0;
        const uint8_t *client = *(const uint8_t *const *)(uintptr_t)(0x147b76950 + g_bg3_moved);
        g_level = client ? *(const uint64_t *)(const void *)(client + 0x1a0) : 0;
        slow(1);
        g_phase = 1, g_began[1] = now;
        all(close_units);
    } else if (g_phase == 1) {
        g_done[1] = now - g_began[1], g_began[2] = now, g_early = EARLY, g_phase = 2;
        all(now_update);
    }
}

// ---- Getting ready
int watch_wanted(void) { return (g_folder = getenv("BG3_WATCH")) && *g_folder && pieces_wanted(); }
#define ROOM(type, many) ((type *)mmap(NULL, (many) * sizeof(type), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0))
static int add(int n, uint8_t *from, size_t size) {
    Range r = {.from = from, .units = size / UNIT};
    mach_vm_address_t alias = 0;
    vm_prot_t now, most;
    if (mach_vm_remap(mach_task_self(), &alias, size, 0, VM_FLAGS_ANYWHERE, mach_task_self(), (mach_vm_address_t)(uintptr_t)from, FALSE, &now, &most, VM_INHERIT_NONE) ||
        mprotect((void *)alias, size, PROT_READ | PROT_WRITE)) return -1;
    r.alias = (uint8_t *)alias, r.mode = ROOM(uint8_t, r.units), r.close = ROOM(uint8_t, r.units), r.words = ROOM(Close *, r.units);
    if (!n) r.backed = ROOM(uint8_t, r.units / PER);
    g_range[n] = r;
    return 0;
}
void watch_start(uint8_t *from, size_t size) {
    g_pairs = ROOM(Pair, PAIRS), g_keys = ROOM(Key, KEYS), g_stubs = mmap(NULL, INSNS * (size_t)STUB, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
    g_part = getenv("BG3_WATCH_PART") && atoi(getenv("BG3_WATCH_PART")) > 0 ? atoi(getenv("BG3_WATCH_PART")) : 1;
    int bad = g_stubs == MAP_FAILED;
    bad = bad || add(0, from, size);
    if (!bad) bg3_overlap_watch = at_place;
    fprintf(stderr, "[watch] %s\n", bad ? "the memory can't be had twice; nothing is watched" : "on");
}
void watch_globals(uint8_t *from, size_t size) {
    if (!bg3_overlap_watch) return;
    void *copy = malloc(size);
    memcpy(copy, from, size);
    if (mmap(from, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON | MAP_FIXED, -1, 0) == from) memcpy(from, copy, size), add(1, from, size);
    else fprintf(stderr, "[watch] not the game's own variables\n");
    free(copy);
}
void watch_new(void *at, size_t size) {
    const Range *r = &g_range[0];
    if (!r->from) return;
    for (size_t u = (size_t)((uint8_t *)at - r->from) / UNIT, e = u + size / UNIT; u < e; u++) r->mode[u] = OPEN, r->backed[u / PER] = 1;
}
void watch_gone(void *at, size_t size) {
    const Range *r = &g_range[0];
    if (!r->from) return;
    memset(r->alias + ((uint8_t *)at - r->from), 0, size);
    for (size_t u = (size_t)((uint8_t *)at - r->from) / UNIT, e = u + size / UNIT; u < e; u++) r->mode[u] = OPEN, r->close[u] = 0, r->backed[u / PER] = 0;
}
