// The hook at the start of the server's tick: a stand-in with the same first instructions, and what the hook makes of its clock.
#include "../platform/os/os.h"
#include "../runtime/src/server_tick.c"
#include <assert.h>

static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "server") && g_off; }

int main(void) {
    setenv("BG3_SERVER_HURRY", "20", 1);
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{0x140001000, 0, 0}, {TICK, 0x40, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    OsCode code;
    assert(!os_code_alloc(&code, 0x4000));
    uint32_t *w = (uint32_t *)(void *)((uint8_t *)code.rw + 0x40);
    for (int i = 0; i < 0x80 / 4; i++) w[i] = 0xd503201f; // nop
    assert(!bg3_server_tick_code(meta, 2, code.rw, 0x4000, (uint64_t)(uintptr_t)code.exec)); // nobody asked for it
    setenv("BG3_SERVER_US", "66666", 1);
    assert(!bg3_server_tick_code(meta, 2, code.rw, 0x4000, (uint64_t)(uintptr_t)code.exec) && w[0] == 0xd503201f); // something else is there
    memcpy(w, start, sizeof start);
    const uint32_t rest[] = {0xaa0403e9 /* mov x9, x4 */, 0xf8408483 /* ldr x3, [x4], #8 */, 0xa8c1348c /* ldp x12, x13, [x4], #16 */,
                             0xa8c13c8e /* ldp x14, x15, [x4], #16 */, 0xa8c17bfd /* ldp x29, x30, [sp], #16 */, 0xd65f03c0 /* ret */};
    memcpy(w + BACK / 4, rest, sizeof rest);
    assert(bg3_server_tick_code(meta, 2, code.rw, 0x4000, (uint64_t)(uintptr_t)code.exec));
    assert(!os_code_seal(&code));

    static uint64_t stack[16];
    static uint8_t object[0x128];
    int64_t shortest = 33333;
    memcpy(object + 0xb0, &shortest, 8);
    bg3_server_frame(); // no tick yet
    register uint64_t x4 __asm__("x4") = (uint64_t)(uintptr_t)(stack + 16), x6 __asm__("x6") = (uint64_t)(uintptr_t)(object + 0xf8), x3 __asm__("x3") = 33;
    register uint64_t x12 __asm__("x12") = 12, x13 __asm__("x13") = 13, x14 __asm__("x14") = 14, x15 __asm__("x15") = 15;
    register uint64_t x9 __asm__("x9") = (uint64_t)(uintptr_t)code.exec + 0x40;
    __asm__ volatile("blr x9" : "+r"(x9), "+r"(x4), "+r"(x3), "+r"(x12), "+r"(x13), "+r"(x14), "+r"(x15) : "r"(x6) : "x16", "x17", "x30", "cc", "memory");
    const uint64_t top = x9, after = x4;
    assert(top == (uint64_t)(uintptr_t)(stack + 11) && after == (uint64_t)(uintptr_t)(stack + 16));
    assert(stack[11] == 33 && stack[12] == 12 && stack[13] == 13 && stack[14] == 14 && stack[15] == 15);

    bg3_server_frame(), memcpy(&shortest, object + 0xb0, 8), assert(shortest == 66666);
    g_off = 1, bg3_server_frame(), memcpy(&shortest, object + 0xb0, 8), assert(shortest == 33333);
    g_off = 0, bg3_server_frame(), memcpy(&shortest, object + 0xb0, 8), assert(shortest == 66666);
    // A press lets it tick as often as the game wants, for a while.
    bg3_server_asked(), bg3_server_frame(), memcpy(&shortest, object + 0xb0, 8), assert(shortest == 33333);
    os_sleep_ns(30000000), bg3_server_frame(), memcpy(&shortest, object + 0xb0, 8), assert(shortest == 66666);
    // After a loading screen for longer, and a press in between doesn't shorten that.
    const uint64_t begins = os_monotonic_ns();
    bg3_server_begins(), assert(g_hurry_until >= begins + 60000000);
    const uint64_t until = g_hurry_until;
    bg3_server_asked(), assert(g_hurry_until == until || os_monotonic_ns() > until - 20000000); // unless the test itself was held up for so long
    os_sleep_ns(100000000), bg3_server_frame(), memcpy(&shortest, object + 0xb0, 8), assert(shortest == 66666);
    // Each game that is loaded has a server of its own. The longest that is allowed, and one beyond it.
    static uint8_t others[2][0x128];
    static const char *const us[2] = {"150000", "150001"};
    static const int64_t becomes[2] = {150000, 33333};
    for (int i = 0; i < 2; i++) {
        shortest = 33333, memcpy(others[i] + 0xb0, &shortest, 8);
        setenv("BG3_SERVER_US", us[i], 1);
        bg3_server_clock = (uint64_t)(uintptr_t)(others[i] + 0xf8);
        bg3_server_frame(), memcpy(&shortest, others[i] + 0xb0, 8), assert(shortest == becomes[i]);
    }
    // How far apart the ticks are: the first is only remembered; one that is late; two between frames; loading doesn't count.
    setenv("BG3_AB", "server+more:3", 1), g_off = 0;
    note_gap(7, 1000000000), note_gap(7, 1100000000), note_gap(8, 1150000000), note_gap(9, 1400000000);
    assert(g_gaps[1].n == 2 && g_gaps[1].late == 1 && g_gaps[1].most == 250 && g_gaps[1].sum == 400 && !g_gaps[0].n);
    g_off = 1, note_gap(11, 1700000000), note_gap(12, 9000000000), note_gap(40, 9100000000);
    assert(g_gaps[0].n == 2 && !g_gaps[0].late && g_gaps[0].most == 150 && g_gaps[1].n == 2);
    puts("ok");
}
