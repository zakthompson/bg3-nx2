// BG3_AB with several names at once: each turn is followed by its opposite, and each name has its own switch.
#include "../runtime/src/vk_ab.c"
#include <assert.h>

volatile uint64_t bg3_played_from = 100;
uint32_t bg3_chip_us(uint32_t *n) { (void)n; return 0; }
int main(void) {
    setenv("BG3_AB", "cloth/people/reach:3", 1);
    assert(!bg3_ab_off("cloth") && !bg3_ab_off("reach") && !bg3_ab_off("eac") && g_many == 3);
    unsigned long long world = 200;
    unsigned seen = 0, before = 0;
    for (int t = 0; t < 60; t++) {
        const unsigned now = (unsigned)(bg3_ab_off("cloth") | bg3_ab_off("people") << 1 | bg3_ab_off("reach") << 2);
        assert(now == g_many_off && !bg3_ab_off("other"));
        if (t % 2) assert((now ^ before) == 7);
        before = now, seen |= 1u << now;
        for (int i = 0; i < 100; i++) bg3_ab_frame(30, ++world);
    }
    assert(seen == 0xff); // every combination came up
    puts("ok");
}
