// Which threads are told to go first, and when.
#define os_thread_prefer told_to
#include "../runtime/src/prefer.c"
#include <assert.h>

static int g_off, g_calls, g_on;
static char g_names[400];
int bg3_ab_off(const char *name) { return !strcmp(name, "prefer") && g_off; }
int told_to(const char *name, int on) {
    g_calls++, g_on = on;
    strcat(strcat(g_names, name), ";");
    return 1;
}
int main(void) {
    unsetenv("BG3_PREFER"), bg3_prefer_frame(), assert(!g_calls);
    setenv("BG3_PREFER", "GameThread,main,,ANameThatIsMuchTooLong", 1);
    bg3_prefer_frame(), assert(g_calls == 3 && g_on && !strcmp(g_names, "GameThread;main;ANameThatIsMuch;"));
    for (int i = 0; i < 299; i++) bg3_prefer_frame();
    assert(g_calls == 3);
    bg3_prefer_frame(), assert(g_calls == 6 && g_on); // again, for new threads
    g_off = 1, bg3_prefer_frame(), assert(g_calls == 9 && !g_on);
    bg3_prefer_frame(), assert(g_calls == 9);
    g_off = 0, bg3_prefer_frame(), assert(g_calls == 12 && g_on);
    puts("ok");
    return 0;
}
