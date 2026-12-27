// BG3_AB with several names at once: each turn is followed by its opposite, and each name has its own switch.
#include "../runtime/src/vk_ab.c"
#include <assert.h>
#include <sys/wait.h>
#include <unistd.h>

volatile uint64_t bg3_played_from = 100;
uint32_t bg3_chip_us(uint32_t *n) { (void)n; return 0; }
int main(void) {
    setenv("BG3_AB", "cloth/people/reach:3", 1);
    int to[2], how;
    assert(!pipe(to));
    if (!fork()) { // the same with the sides changed
        setenv("BG3_AB_SWAP", "1", 1);
        unsigned long long w = 200;
        for (int t = 0; t < 60; t++) {
            const unsigned char now = (unsigned char)(bg3_ab_off("cloth") | bg3_ab_off("people") << 1 | bg3_ab_off("reach") << 2);
            assert(write(to[1], &now, 1) == 1);
            for (int i = 0; i < 100; i++) bg3_ab_frame(30, ++w);
        }
        _exit(0);
    }
    assert(wait(&how) > 0 && !how);
    assert(!bg3_ab_off("cloth") && !bg3_ab_off("reach") && !bg3_ab_off("eac") && g_many == 3);
    unsigned long long world = 200;
    unsigned seen = 0, before = 0;
    for (int t = 0; t < 60; t++) {
        const unsigned now = (unsigned)(bg3_ab_off("cloth") | bg3_ab_off("people") << 1 | bg3_ab_off("reach") << 2);
        assert(now == g_many_off && !bg3_ab_off("other"));
        if (t % 2) assert((now ^ before) == 7);
        unsigned char other;
        assert(read(to[0], &other, 1) == 1 && other == (now ^ 7)); // the other one in each turn
        before = now, seen |= 1u << now;
        for (int i = 0; i < 100; i++) bg3_ab_frame(30, ++world);
    }
    assert(seen == 0xff); // every combination came up
    puts("ok");
}
