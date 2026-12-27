// Which threads are told to go first, and when; and that the guard lets the others run.
#define os_thread_prefer told_to
#define os_thread_cores confined
#define os_thread_start starts
#define os_stuck_report reports
#define os_busy_report reports
#include "../runtime/src/prefer.c"
#include <assert.h>

volatile uint64_t bg3_frames_presented;
static int g_off, g_calls, g_on, g_started;
static char g_names[1000];
static int g_all, g_confined;
static uint32_t g_cores = 99;
int bg3_ab_off(const char *name) { return (!strcmp(name, "prefer") && g_off) || (!strcmp(name, "loading") && g_all); }
int confined(const char *name, uint32_t n) { return assert(name && *name), g_confined++, g_cores = n, 1; }
int told_to(const char *name, int on) {
    g_calls++, g_on = on;
    strcat(strcat(g_names, name), ";");
    return 1;
}
static int g_reports;
static const char *g_why = "";
void reports(const char *why) { g_reports++, g_why = why; }
int starts(void (*fn)(void *), void *arg, size_t stack) { return (void)arg, (void)stack, g_started += fn == like_the_others ? 1 : 10, 0; }

static uint64_t g_ms = 1000, g_pictures;
static uint32_t g_beats;
static int after(uint32_t ms, int beats, int pictures) { // this much later, looking every 10 ms
    int on = -1;
    for (uint32_t i = 0; i < ms; i += 10) g_ms += 10, g_beats += (uint32_t)beats, g_pictures += (uint64_t)pictures, on = guard(g_ms * MS, g_beats, g_pictures);
    return on;
}
int main(void) {
    unsetenv("BG3_PREFER"), bg3_prefer_frame(), assert(!g_started && !g_want);
    setenv("BG3_PREFER", "GameThread,main,,ANameThatIsMuchTooLong", 1), setenv("BG3_LOAD_CORES", "1", 1);
    assert(!after(20, 1, 1) && !g_calls); // nobody asked for it yet
    bg3_prefer_frame(), assert(g_started == 11 && g_want);
    assert(after(10, 1, 1) && g_calls == 3 && g_on && !strcmp(g_names, "GameThread;main;ANameThatIsMuch;"));
    assert(g_confined == 5 && g_cores == 1 && after(1000, 1, 1) && g_calls == 3 && g_confined == 5); // those that load, once
    g_all = 1, bg3_prefer_frame(), assert(after(10, 1, 1) && g_confined == 10 && !g_cores && g_calls == 3);
    g_all = 0, bg3_prefer_frame(), assert(after(10, 1, 1) && g_confined == 15 && g_cores == 1);
    for (int i = 0; i < 297; i++) bg3_prefer_frame();
    assert(g_started == 11 && after(10, 1, 1) && g_calls == 6 && g_on); // again, for new threads
    g_off = 1, bg3_prefer_frame(), assert(!after(10, 1, 1) && g_calls == 9 && !g_on && !after(100, 1, 1) && g_calls == 9);
    g_off = 0, bg3_prefer_frame(), assert(after(10, 1, 1) && g_calls == 12 && g_on);

    assert(after(60, 0, 1) && !g_no_core); // drawing keeps all cores busy for a while: that is allowed
    assert(after(10, 1, 1) && after(60, 0, 1) && !after(10, 0, 1) && !g_on && g_no_core == 1 && g_calls == 15);
    assert(!after(500, 0, 1) && g_no_core == 1 && g_calls == 15); // still nothing: it stays that way, and counts once
    assert(!after(240, 1, 1) && after(10, 1, 1) && g_on && g_calls == 18); // they run again, and a little later the six go first again
    assert(after(300, 1, 0) && !after(10, 1, 0) && !g_on && g_no_picture == 1 && g_no_core == 1 && !g_cores); // no picture: loading gets all cores
    assert(!after(3000, 1, 0) && !after(240, 1, 1) && after(10, 1, 1) && g_on && g_longest == 570 && g_cores == 1);
    assert(!g_reports); // 3 s without a picture are nothing special while loading

    g_ms += 60000, assert(after(100, 1, 1) && !g_reports); // the console slept
    assert(!after(10500, 1, 0) && g_reports == 1 && !after(100, 1, 1) && g_reports == 2 && strstr(g_why, "by itself"));
    assert(after(1000, 1, 1) && g_reports == 2); // that wasn't a reason to stop it for good
    assert(!after(13000, 1, 0) && g_reports == 4 && !after(60000, 1, 0) && g_reports == 5);
    assert(!after(10, 1, 1) && g_reports == 6 && strstr(g_why, "PICTURES AGAIN"));
    assert(!after(30000, 1, 1) && !after(30000, 1, 0) && g_reports == 6); // for good, and nothing more to say
    puts("ok");
    return 0;
}
