// When the camera is in a conversation, and what rate that means: a stand-in for the game's lists and for the start of its system.
#include "../platform/os/os.h"
#include "../runtime/src/conversation.c"
#include <assert.h>

int bg3_render_docked;
int bg3_corners_wanted(void) { return 0; }
static uint64_t g_stack[80];
static uint8_t g_world[0x200], g_lists[4 * 0x58], g_entries[3][2 * 0x40], g_things[4][0x200];
static void put(void *at, const void *p) { const uint64_t v = (uint64_t)(uintptr_t)p; memcpy(at, &v, 8); }
static void list(int i, const uint8_t *entries, uint32_t n) { put(g_lists + i * 0x58 + 0x30, entries), memcpy(g_lists + i * 0x58 + 0x2c, &n, 4); }
static void things(int i, uint32_t n) { memcpy(g_things[i] + 0x1ec, &n, 4); }
static void run(uint64_t code) {
    register uint64_t x4 __asm__("x4") = (uint64_t)(uintptr_t)(g_stack + 70), x9 __asm__("x9") = code, x6 __asm__("x6") = (uint64_t)(uintptr_t)g_world, x7 __asm__("x7") = 7;
    register uint64_t x15 __asm__("x15") = 15, x5 __asm__("x5") = 5, x13 __asm__("x13") = 13, x14 __asm__("x14") = 14, x3 __asm__("x3") = 3, x12 __asm__("x12") = 12;
    register double d9 __asm__("d9") = 9.5;
    __asm__ volatile("str x30, [sp, #-16]!\n blr x9\n ldr x30, [sp], #16" : "+r"(x4), "+r"(x9), "+r"(x6), "+r"(x7), "+r"(x15), "+r"(x5), "+r"(x13), "+r"(x14), "+r"(x3), "+r"(x12), "+w"(d9)
                     :: "x0", "x1", "x2", "x8", "x10", "x11", "x16", "x17", "x22", "x23", "x27", "x28", "cc", "memory");
    assert(x4 == (uint64_t)(uintptr_t)(g_stack + 64) && x6 == (uint64_t)(uintptr_t)g_world && x7 == 7 && x15 == 15 && x3 == 3 && d9 == 9.5);
    assert(g_stack[68] == 15 && g_stack[69] == 5 && g_stack[66] == 13 && g_stack[67] == 14 && g_stack[64] == 3 && g_stack[65] == 12); // as the game's own start does
}
int main(void) {
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{0x140001000, 0, 0}, {SYSTEM, 0x40, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    OsCode code;
    assert(!os_code_alloc(&code, 0x4000));
    uint8_t *w = (uint8_t *)code.rw + 0x40;
    const uint32_t end[2] = {0xa8c17bfd /* ldp x29, x30, [sp], #16 */, 0xd65f03c0 /* ret */};
    memcpy(w, start, 16), memcpy(w + 16, end, 8);
    // The numbers of the lists lie here instead of in the game.
    static uint8_t numbers[0x140000];
    const uint64_t moved = (uint64_t)(uintptr_t)numbers - 0x140000000 - PARTY, exec = (uint64_t)(uintptr_t)code.exec;
    assert(CAMERAS - PARTY + 4 <= sizeof numbers && FIGHTING > PARTY && FIGHTING - PARTY + 4 <= sizeof numbers);
    assert(!bg3_conversation_code(meta, 2, code.rw, 0x4000, exec, moved) && !memcmp(w, start, 16)); // not asked for
    setenv("BG3_SCENE_FPS", "24", 1);
    assert(!bg3_conversation_code(meta, 1, code.rw, 0x4000, exec, moved));
    w[0] ^= 1, assert(!bg3_conversation_code(meta, 2, code.rw, 0x4000, exec, moved)), w[0] ^= 1;
    assert(bg3_conversation_code(meta, 2, code.rw, 0x4000, exec, moved) && !os_code_seal(&code));

    const int32_t none = -1, cameras = 1, party = 2, fighting = 3;
    memcpy(numbers + CAMERAS - PARTY, &none, 4), memcpy(numbers, &party, 4), memcpy(numbers + FIGHTING - PARTY, &fighting, 4);
    run(exec + 0x40), assert(!bg3_conversation_on()); // no lists yet
    put(g_world + 0x198, g_lists), run(exec + 0x40), assert(!bg3_conversation_on());
    memcpy(numbers + CAMERAS - PARTY, &cameras, 4);
    for (int i = 0; i < 2; i++) put(g_entries[0] + i * 0x40 + 0x30, g_things[i]);
    put(g_entries[1] + 0x30, g_things[2]);
    list(1, g_entries[0], 2), list(2, g_entries[1], 1);
    put(g_entries[2] + 0x30, g_things[3]), list(3, g_entries[2], 1);
    things(1, 58), run(exec + 0x40), assert(!bg3_conversation_on() && bg3_conversation_rate(30) == 30); // the main menu: cameras, but no party
    things(1, 0), things(2, 4), run(exec + 0x40), assert(!bg3_conversation_on()); // walking about
    things(1, 2), things(3, 1), run(exec + 0x40), assert(!bg3_conversation_on() && bg3_conversation_rate(30) == 30), things(3, 0); // a battle that has scene cameras
    things(1, 37), run(exec + 0x40), assert(bg3_conversation_on() && bg3_conversation_rate(30) == 24);
    assert(bg3_conversation_rate(60) == 60 && bg3_conversation_rate(20) == 20 && bg3_conversation_rate(24) == 24); // not held, or lower already
    // The party's figures, from the same list: four things of one kind, whose components lie on two pages
    static const char who[5] = "abcd";
    static uint8_t pages[2][3 * 16], visuals[2][4 * 16];
    static uint64_t page[2];
    const uint16_t kinds[3] = {0x11, 0x7ce, 0x812};
    const uint8_t slots[3] = {0, 2, 1};
    const uint32_t places[4] = {0x00000, 0x20000, 0x10001, 0x30001}, kind = 0x87ce, three = 3; // (which on the page) << 16 | page; the top bit of a kind isn't part of it
    uint8_t *const party_things = g_things[2];
    memcpy(numbers + (VISUAL - 0x140000000 - PARTY), &kind, 4), memcpy(party_things + 0x19c, &three, 4);
    put(party_things + 0x1a0, kinds), put(party_things + 0x1b0, slots), put(party_things + 0x1f0, places);
    run(exec + 0x40), assert(!bg3_party_has(who)); // no pages yet
    for (int i = 0; i < 2; i++) page[i] = (uint64_t)(uintptr_t)pages[i], put(pages[i] + 2 * 16, visuals[i]);
    put(party_things + 0x138, page);
    run(exec + 0x40), assert(!bg3_party_has(NULL) && !bg3_party_has(who)); // without a figure yet
    for (int i = 0; i < 4; i++) put(visuals[places[i] & 0xffff] + (places[i] >> 16) * 16, who + i);
    run(exec + 0x40);
    for (int i = 0; i < 4; i++) assert(bg3_party_has(who + i));
    assert(!bg3_party_has(NULL) && !bg3_party_has(visuals));
    things(2, 3), run(exec + 0x40), assert(bg3_party_has(who + 2) && !bg3_party_has(who + 3)), things(2, 4);
    const uint32_t other = 0x813;
    memcpy(numbers + (VISUAL - 0x140000000 - PARTY), &other, 4), run(exec + 0x40), assert(!bg3_party_has(who)); // things without a figure
    bg3_render_docked = 1, assert(bg3_conversation_rate(30) == 30), bg3_render_docked = 0;
    things(1, 0), run(exec + 0x40), assert(bg3_conversation_rate(30) == 24); // the next scene may follow at once
    os_sleep_ns(LINGER + 50000000), run(exec + 0x40), assert(!bg3_conversation_on() && bg3_conversation_rate(30) == 30);
    puts("ok");
    return 0;
}
