// When there is shade in the corners: the byte in the game's options, by conversation, docked or not, and the setting.
#include "../runtime/src/corners.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

uint64_t g_bg3_moved;
int bg3_render_docked;
static int g_talks, g_off;
int bg3_conversation_on(void) { return g_talks; }
int bg3_ab_off(const char *name) { return !strcmp(name, "corners") && g_off; }
static uint8_t g_options[0x100];
static uint64_t g_at;
static uint8_t after(uint8_t before) { return g_options[SSAO] = before, bg3_corners_frame(), g_options[SSAO]; }
static void with(const char *setting, uint8_t walking, uint8_t talking) { // 2: stays as it was
    if (fork()) { int how; assert(wait(&how) > 0 && !how); return; }
    if (setting) setenv("BG3_CORNERS", setting, 1); else unsetenv("BG3_CORNERS");
    g_at = 0, bg3_corners_frame(), g_at = ~0ull, bg3_corners_frame(); // no options yet
    g_at = (uint64_t)(uintptr_t)g_options;
    for (uint8_t was = 0; was < 2; was++) {
        assert(after(was) == (walking == 2 ? was : walking));
        g_talks = 1, assert(after(was) == (talking == 2 ? was : talking)), g_talks = 0;
    }
    if (bg3_corners_wanted()) {
        bg3_render_docked = 1, assert(after(0) == 1), bg3_render_docked = 0;
        g_off = 1, assert(after(0) == 1);
    }
    _exit(0);
}
int main(void) {
    g_bg3_moved = (uint64_t)(uintptr_t)&g_at - 0x140000000 - OPTIONS;
    with(NULL, 2, 2), with("0", 2, 2), with("1", 1, 1), with("2", 0, 1);
    puts("ok");
}
