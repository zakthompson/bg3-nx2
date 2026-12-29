#include "../runtime/src/game_set.c"
#include <assert.h>

uint64_t g_bg3_moved;
static int g_off;
static const char *g_which = "set";
int bg3_ab_off(const char *name) { return !strcmp(name, g_which) && g_off; }
static struct { float f; uint8_t b[4]; int32_t *p; } g __attribute__((aligned(0x4000)));

int main(void) {
    static int32_t behind[4] = {1, 2, 3, 4};
    static Set s[MOST];
    assert(parse("10", s) == -1 && parse("10=x3", s) == -1 && parse("10=f1,zz=f1", s) == -2 && parse("10=f", s) == -1 && parse("1>2>3>4>5=b1", s) == -1);
    assert(parse("1b75318=f0.3,7d6b180>3c=b0,8=i?", s) == 3 && s[1].steps == 2 && s[1].step[1] == 0x3c && s[1].size == 1 && s[2].ask);
    g.f = 1, g.b[0] = 2, g.b[1] = 9, g.p = behind;
    g_bg3_moved = (uint64_t)(uintptr_t)&g - 0x140000000;
    setenv("BG3_SET", "0=f0.25,4=b7,8>8=i-5,8>4=i?", 1);
    bg3_game_set_frame();
    assert(g.f == 0.25f && g.b[0] == 7 && g.b[1] == 9 && behind[2] == -5 && behind[1] == 2);
    g_off = 1, bg3_game_set_frame();
    assert(g.f == 1 && g.b[0] == 2 && behind[2] == 3);
    g_off = 0, bg3_game_set_frame();
    assert(g.f == 0.25f && behind[2] == -5);
    g_which = "set2", g_off = 1, bg3_game_set_frame(); // the second change by itself
    assert(g.f == 0.25f && g.b[0] == 2 && behind[2] == -5);
    g_off = 0, bg3_game_set_frame();
    assert(g.b[0] == 7);
    int32_t *const real = g.p;
    const int64_t bad[] = {-1, 0, 8, -0x10000, INT64_MIN}; // what a pointer holds before there is an object
    for (int i = 0; i < 5; i++) memcpy(&g.p, &bad[i], 8), bg3_game_set_frame();
    g.p = real, behind[2] = 3, bg3_game_set_frame();
    assert(behind[2] == -5);
    puts("ok");
}
