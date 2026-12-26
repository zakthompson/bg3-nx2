// BG3_PREFER_GUARD=0: the guard only watches until the program has stood still for 12 s.
#define main other_main
#include "prefer_test.c"
#undef main
int main(void) {
    setenv("BG3_PREFER", "GameThread", 1), setenv("BG3_PREFER_GUARD", "0", 1);
    bg3_prefer_frame(), assert(after(100, 1, 1) && g_calls == 1);
    assert(after(9000, 0, 0) && g_calls == 1 && !g_reports && !g_no_core && !g_no_picture); // it doesn't step in
    assert(after(1500, 0, 0) && g_reports == 1 && g_on && !after(2000, 0, 0) && g_reports == 2 && !g_on && g_calls == 2);
    assert(!after(10, 1, 1) && g_reports == 3 && strstr(g_why, "PICTURES AGAIN") && g_longest > 9000);
    puts("ok");
    return 0;
}
