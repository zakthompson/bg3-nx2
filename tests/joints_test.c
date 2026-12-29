// The solver's rounds, and who is awake: stand-ins for the starts of the two functions and for PhysX's things.
#include "../platform/os/os.h"
#include "../runtime/src/joints.c"
#include <assert.h>

static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "joints") && g_off; }
static uint64_t g_stack[80];
static void run(uint64_t code, uint64_t rdi, uint64_t rsi, int saved) { // saved: how many of the game's registers the start puts on its stack
    register uint64_t x4 __asm__("x4") = (uint64_t)(uintptr_t)(g_stack + 70), x9 __asm__("x9") = code, x6 __asm__("x6") = rsi, x7 __asm__("x7") = rdi, x3 __asm__("x3") = 3;
    register double d1 __asm__("d1") = 1.5;
    __asm__ volatile("str x30, [sp, #-16]!\n blr x9\n ldr x30, [sp], #16" : "+r"(x4), "+r"(x9), "+r"(x6), "+r"(x7), "+r"(x3), "+w"(d1)
                     :: "x0", "x1", "x2", "x5", "x8", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x22", "x23", "x27", "x28", "cc", "memory");
    assert(x4 == (uint64_t)(uintptr_t)(g_stack + 70 - saved) && x6 == rsi && x7 == rdi && x3 == 3 && d1 == 1.5);
}
static void put64(uint8_t *at, const void *p) { const uint64_t v = (uint64_t)(uintptr_t)p; memcpy(at, &v, 8); }
int main(void) {
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{SOLVE, 0x40, 0}, {CHECK, 0x400, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    OsCode code;
    assert(!os_code_alloc(&code, 0x4000));
    uint8_t *w = code.rw;
    const uint32_t end[2] = {0xa8c17bfd /* ldp x29, x30, [sp], #16 */, 0xd65f03c0 /* ret */};
    memcpy(w + 0x40, solve_is, 16), memcpy(w + 0x50, end, 8);
    memcpy(w + 0x400, check_is, 16), memcpy(w + 0x410, end, 8), memcpy(w + 0x600, end, 8);
#define CODE(n) bg3_joints_code(meta, n, w, 0x4000, (uint64_t)(uintptr_t)code.exec)
    assert(!CODE(2)); // not asked for
    setenv("BG3_JOINT_ROUNDS", "4", 1);
    assert(!CODE(1)); // not there
    w[0x41] ^= 1, assert(!CODE(2)), w[0x41] ^= 1;
    assert(CODE(2) && !memcmp(w + 0x400, check_is, 16)); // only the solver
    memcpy(w + 0x40, solve_is, 16), setenv("BG3_AWAKE_LOG", "1", 1);
    assert(CODE(2) && memcmp(w + 0x400, check_is, 16) && !os_code_seal(&code));
    const uint64_t solve = (uint64_t)(uintptr_t)code.exec + 0x40, check = (uint64_t)(uintptr_t)code.exec + 0x400;

    static uint32_t island[0x40];
    island[0] = 10, island[1] = 1, run(solve, 7, (uint64_t)(uintptr_t)island, 6);
    assert(island[0] == 4 && island[1] == 1 && g_iterations[10] == 1);
    island[0] = 3, run(solve, 7, (uint64_t)(uintptr_t)island, 6), assert(island[0] == 3);
    g_off = 1, bg3_joints_frame(), island[0] = 10, run(solve, 7, (uint64_t)(uintptr_t)island, 6), assert(island[0] == 10);
    g_off = 0, bg3_joints_frame(), run(solve, 7, (uint64_t)(uintptr_t)island, 6), assert(island[0] == 4);

    static uint8_t body[2][0x80], core[0x40], part[0x80], own[0x40];
    static uint64_t parts[1];
    const uint32_t eleven = 11;
    parts[0] = (uint64_t)(uintptr_t)part, put64(part + 0x50, own);
    for (int i = 0; i < 2; i++) memcpy(body[i] + 0x30, &eleven, 4), put64(body[i] + 0x28, parts), put64(body[i] + 0x10, core);
    for (int step = 0; step < 5; step++) for (int i = 0; i < 2; i++) if (!i || step != 2) run(check, (uint64_t)(uintptr_t)body[i], 6, 0);
    assert(g_body[0].steps == 5 && g_body[0].parts == 11 && g_body[1].steps == 2); // the second one slept for a step
    memset(body[1] + 0x30, 0, 4), run(check, (uint64_t)(uintptr_t)body[1], 6, 0), assert(g_body[1].steps == 2); // empty: the way out
    // the limit for large islands; last, because the hooks go back into the other copy from here on
    static uint8_t other[0x4000]; // the first copy is sealed
    memcpy(other + 0x40, solve_is, 16), memcpy(other + 0x400, check_is, 16), unsetenv("BG3_AWAKE_LOG"), unsetenv("BG3_JOINT_ROUNDS"), setenv("BG3_JOINT_WORK", "2000", 1);
    assert(bg3_joints_code(meta, 2, other, sizeof other, (uint64_t)(uintptr_t)other) && !memcmp(other + 0x400, check_is, 16) && !g_most && g_work == 2000 && !g_log);
    static const uint32_t cases[][3] = {{64, 290, 6}, {64, 1000, 4}, {64, 20, 64}, {64, 45, 44}, {10, 100, 10}, {10, 250, 8}, {3, 5000, 3}, {64, 0, 64}}; // rounds, groups; rounds then
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        island[0] = cases[i][0], island[0x10] = cases[i][1], bg3_joints_solve((uint64_t)(uintptr_t)island);
        assert(island[0] == cases[i][2] && island[0x10] == cases[i][1] && island[1] == 1);
    }
    g_off = 1, bg3_joints_frame(), island[0] = 64, island[0x10] = 290, bg3_joints_solve((uint64_t)(uintptr_t)island), assert(island[0] == 64);
    g_off = 0, bg3_joints_frame(), g_most = 5, bg3_joints_solve((uint64_t)(uintptr_t)island), assert(island[0] == 5), g_most = 0; // both: the smaller one
    puts("ok");
}
