// Every frame GameThread goes through more than 400 systems, nearly all one after the other, and the drawing waits for it. Some of
// them work out things that nobody misses for a frame or two.
//
//   BG3_SLOW_SYSTEMS=<n>  runs the systems below only every n-th frame (2 to 10), each in another one. With BG3_AB=systems:<seconds>
//                         in turns with the game's own way.
//
// None of them is told how much time has passed since its last run, and what they work out stays as it was meanwhile. Requests that
// are there for one frame only would be lost: a system that takes such runs whenever there is one. Which ones it takes is known
// from the queries that its code asks for, as the game's program has names for the numbers of those.
//
// The hook sits at the beginning of a system's function, which then returns at once. The game runs whatever comes after the system
// as always.
#include "system_rate.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, SYSTEMS = 3, HOOK = 128, REQUESTS = 2 };
static const struct { uint64_t fn, requests[REQUESTS]; uint32_t is[4]; const char *what; } place[SYSTEMS] = {
    {0x142920ae0, {0, 0}, {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xf81f8c85 /* str x5, [x4, #-8]! */, 0xaa0403e5 /* mov x5, x4 */, 0xa9bf3c8e /* stp x14, x15, [x4, #-16]! */},
     "what stands between the camera and the characters"},
    {0x14292b930, {0x147d57170, 0x147d571a0}, {0xa9bf7bfd, 0xd100a084 /* sub x4, x4, #0x28 */, 0xf94108c2 /* ldr x2, [x6, #0x210] */, 0xaa0403e0 /* mov x0, x4 */},
     "which sounds are muffled"}, // requests: another quality of this, other settings
    {0x142e42b70, {0, 0}, {0xa9bf7bfd, 0xf940ccc0 /* ldr x0, [x6, #0x198] */, 0xea00001f /* tst x0, x0 */, 0x54000980 /* b.eq, to 0x13c */}, "what is picked"},
};
uint64_t bg3_system_rate_on[SYSTEMS]; // where each goes on
static uint32_t g_every, g_runs_all, g_calls[SYSTEMS], g_left[SYSTEMS], g_asked[SYSTEMS];
static uint64_t g_request[SYSTEMS][REQUESTS]; // where the numbers of the queries are, 0: none
extern char bg3_system_rate_hooks[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define AT(r, s) "adrp " r ", _" s "@PAGE\n add " r ", " r ", _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define AT(r, s) "adrp " r ", " s "\n add " r ", " r ", :lo12:" s "\n"
#endif
// At the beginning of a function the game has its arguments in x7, x6, x2, x1, x8, x9 (none in the vector registers here), its stack
// in x4 and what has to be kept in x3, x5, x12 to x15. x16, x17, x22 and x23 are free. The return address is on the game's stack.
#define BEGIN(k) ".p2align 7\n stp x29, x30, [sp, #-160]!\n mov w17, #" k "\n bl 9f\n ldp x29, x30, [sp], #160\n cbnz w16, 1f\n" \
                 "ldr x16, [x4], #8\n mov w17, #0\n ret\n1:" AT("x16", "bg3_system_rate_on") "ldr x16, [x16, #8*" k "]\n"
__asm__(".text\n.p2align 7\n.globl " SYM("bg3_system_rate_hooks") "\n" SYM("bg3_system_rate_hooks") ":\n"
        BEGIN("0") "stp x29, x30, [sp, #-16]!\n str x5, [x4, #-8]!\n mov x5, x4\n stp x14, x15, [x4, #-16]!\n br x16\n"
        BEGIN("1") "stp x29, x30, [sp, #-16]!\n sub x4, x4, #0x28\n ldr x2, [x6, #0x210]\n mov x0, x4\n br x16\n"
        BEGIN("2") "stp x29, x30, [sp, #-16]!\n ldr x0, [x6, #0x198]\n tst x0, x0\n b.ne 2f\n add x16, x16, #0x12c\n2: br x16\n"
        ".p2align 7\n9: str x30, [sp, #16]\n stp x0, x1, [sp, #24]\n stp x2, x3, [sp, #40]\n stp x4, x5, [sp, #56]\n stp x6, x7, [sp, #72]\n"
        "stp x8, x9, [sp, #88]\n stp x10, x11, [sp, #104]\n stp x12, x13, [sp, #120]\n stp x14, x15, [sp, #136]\n mov w0, w17\n mov x1, x6\n bl " SYM("bg3_system_runs") "\n mov w16, w0\n"
        "ldp x0, x1, [sp, #24]\n ldp x2, x3, [sp, #40]\n ldp x4, x5, [sp, #56]\n ldp x6, x7, [sp, #72]\n ldp x8, x9, [sp, #88]\n ldp x10, x11, [sp, #104]\n ldp x12, x13, [sp, #120]\n ldp x14, x15, [sp, #136]\n"
        "ldr x30, [sp, #16]\n ret\n");

static uint64_t at64(const uint8_t *p, uint64_t at) { uint64_t v; memcpy(&v, p + at, 8); return v; }
static uint32_t at32(const uint8_t *p, uint64_t at) { uint32_t v; memcpy(&v, p + at, 4); return v; }
static int any(const uint8_t *world, uint64_t number_at) { // does the query find anything? as the game looks, e.g. in 142e42b70
    const uint8_t *queries = (const uint8_t *)(uintptr_t)at64(world, 0x198);
    int32_t number;
    memcpy(&number, (const void *)(uintptr_t)number_at, 4);
    if (!queries || number < 0) return 1; // not known: better run it
    const uint8_t *query = queries + (uint64_t)number * 0x58, *kinds = (const uint8_t *)(uintptr_t)at64(query, 0x30);
    const uint32_t n = kinds ? at32(query, 0x2c) : 0;
    for (uint32_t i = 0; i < n; i++) if (at32((const uint8_t *)(uintptr_t)at64(kinds, i * 0x40ull + 0x30), 0x1ec)) return 1;
    return 0;
}
__attribute__((used)) int bg3_system_runs(uint32_t k, const uint8_t *world) {
    const uint32_t call = __atomic_fetch_add(&g_calls[k], 1, __ATOMIC_RELAXED);
    if (__atomic_load_n(&g_runs_all, __ATOMIC_RELAXED) || (call + k) % g_every == 0) return 1;
    for (int r = 0; r < REQUESTS; r++)
        if (g_request[k][r] && any(world, g_request[k][r])) { __atomic_fetch_add(&g_asked[k], 1, __ATOMIC_RELAXED); return 1; }
    __atomic_fetch_add(&g_left[k], 1, __ATOMIC_RELAXED);
    return 0;
}

int bg3_system_rate_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at, uint64_t moved) {
    const char *e = getenv("BG3_SLOW_SYSTEMS");
    const int every = e ? atoi(e) : 0;
    if (every < 2 || every > 10) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t at[SYSTEMS];
    uint32_t found = 0;
    for (uint32_t i = 0; i < fns; i++)
        for (int k = 0; k < SYSTEMS; k++) if (f[i].va == place[k].fn) at[k] = f[i].off, found |= 1u << k;
    int fits = found == (1u << SYSTEMS) - 1;
    for (int k = 0; fits && k < SYSTEMS; k++) fits = at[k] + 16 <= code_size && !memcmp(code + at[k], place[k].is, 16);
    if (!fits) {
        fprintf(stderr, "[seldom] the systems aren't what was expected; all run in every frame\n");
        return 0;
    }
    g_every = (uint32_t)every;
    for (int k = 0; k < SYSTEMS; k++) {
        const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
        const uint64_t to = (uint64_t)(uintptr_t)(bg3_system_rate_hooks + HOOK * k);
        for (int r = 0; r < REQUESTS; r++) g_request[k][r] = place[k].requests[r] ? place[k].requests[r] + moved : 0;
        bg3_system_rate_on[k] = runs_at + at[k] + 16;
        memcpy(code + at[k], jump, 8), memcpy(code + at[k] + 8, &to, 8);
        fprintf(stderr, "[seldom] only every %d frames: %s\n", every, place[k].what);
    }
    return 1;
}
void bg3_system_rate_frame(void) {
    static uint32_t frame;
    if (!g_every) return;
    __atomic_store_n(&g_runs_all, bg3_ab_off("systems"), __ATOMIC_RELAXED);
    if (++frame % 300) return;
    char text[200];
    int l = 0;
    for (int k = 0; k < SYSTEMS; k++)
        l += snprintf(text + l, sizeof text - (size_t)l, "%s %u of %u (%u for a request)", k ? "," : "", __atomic_exchange_n(&g_left[k], 0, __ATOMIC_RELAXED), __atomic_exchange_n(&g_calls[k], 0, __ATOMIC_RELAXED),
                      __atomic_exchange_n(&g_asked[k], 0, __ATOMIC_RELAXED));
    fprintf(stderr, "[seldom] 300 frames; left out:%s\n", text);
}
