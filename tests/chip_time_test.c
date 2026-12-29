// How long the chip works on a frame, from spans that overlap, and when that is too long.
#include "../runtime/src/chip_time.c"
#include <assert.h>

static int after(int on, double chip, double frame) { for (int i = 0; i < 200; i++) on = busy(on, chip, frame); return on; }
int main(void) {
    uint64_t span[4][2] = {{50, 60}, {0, 10}, {5, 20}, {6, 8}};
    assert(bg3_chip_covered(span, 4) == 30 && !bg3_chip_covered(span, 0));
    int on = after(0, 28, 33.3);
    assert(!on && (on = after(on, 32, 33.3)));
    assert((on = after(on, 32 - 3.2 - 1.8, 33.3))); // it has more time because of it
    for (int i = 0; i < 200; i++) on = busy(on, i % 20 ? 28 : 0, 33.3); // not always known
    assert(on && busy(on, 5, 900));
    assert(!after(on, 28, 41.7)); // a conversation
    assert(after(0, 36, 36) && !bg3_chip_busy());
    puts("ok");
}
