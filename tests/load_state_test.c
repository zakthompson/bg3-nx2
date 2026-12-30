// The rate of pictures while the game loads: which of its states count, and that the cap comes back.
#include "../runtime/src/load_state.c"
#include <assert.h>

static int g_begins;
void bg3_server_begins(void) { g_begins++; }
static uint8_t g_program[0x200000]; // stands for the part of the game's program with the client's address and the names of the states
static uint64_t g_client[0x90 / 8 + 1], g_table[8], g_object[1];
static struct { uint64_t object; uint32_t state; } g_machine;
int main(void) {
    setenv("BG3_LOAD_FPS", "60", 1);
    const uint64_t moved = (uint64_t)(uintptr_t)g_program - NAMES;
    const char *name = "a state";
    for (int i = 0; i < STATES; i++) memcpy(g_program + i * 8, &name, 8);
    const uint64_t client = (uint64_t)(uintptr_t)g_client;
    bg3_load_state_frame(moved), assert(bg3_load_state() == -1 && bg3_load_rate(30) == 30); // the client isn't there yet
    memcpy(g_program + (CLIENT - NAMES), &client, 8);
    bg3_load_state_frame(moved), assert(bg3_load_state() == -1);
    g_client[0x88 / 8] = (uint64_t)(uintptr_t)&g_machine;
    bg3_load_state_frame(moved), assert(bg3_load_state() == -1);
    g_object[0] = (uint64_t)(uintptr_t)g_table, g_machine.object = (uint64_t)(uintptr_t)g_object;
    static const struct { int state, waits; } those[] = {{6, 1}, {7, 0}, {10, 1}, {11, 1}, {12, 1}, {17, 1}, {18, 0}, {16, 0}, {21, 0}, {25, 0}, {26, 0}, {28, 0}, {33, 1}, {0, 0}};
    for (unsigned i = 0; i < sizeof those / sizeof *those; i++) {
        g_machine.state = (uint32_t)those[i].state, bg3_load_state_frame(moved);
        assert(bg3_load_state() == those[i].state && bg3_loading() == those[i].waits && bg3_load_rate(30) == (those[i].waits ? 60 : 30));
        assert(bg3_load_rate(24) == (those[i].waits ? 60 : 24) && bg3_load_rate(60) == 60 && bg3_load_rate(120) == 120 && bg3_load_rate(0) == 0); // never less, and no cap stays none
    }
    g_machine.state = 17, bg3_load_state_frame(moved), g_machine.state = 1000, bg3_load_state_frame(moved);
    assert(bg3_load_state() == 17); // no state of the game: as before
    g_begins = 0, g_machine.state = 18, bg3_load_state_frame(moved), bg3_load_state_frame(moved), assert(g_begins == 1); // a level begins: once
    g_machine.state = 21, bg3_load_state_frame(moved), g_machine.state = 18, bg3_load_state_frame(moved), assert(g_begins == 1); // saved in between: it goes on
    puts("load_state_test: ok");
    return 0;
}
