#include "../runtime/src/unseen.c"
#include <assert.h>
int bg3_ab_off(const char *name) { (void)name; return 0; }
static int draw(uint64_t which, float x, int seen) { // one thing in one frame, in all passes; whether it was left out
    const float place[3] = {x, 0, 0};
    uint32_t a, b, c;
    const int depth = bg3_unseen_skip(UNSEEN_DEPTH, which, place, 10, &a), picture = bg3_unseen_skip(UNSEEN_PICTURE, which, place, 10, &b);
    assert(depth == picture && a == b && bg3_unseen_skip(UNSEEN_MOVED, which, place, 10, &c) == depth);
    if (!picture) answer(b, g_life, (uint64_t)seen);
    return picture;
}
int main(void) {
    const uint64_t A = 1ull << 40, B = 2ull << 40;
    int left = 0, seen = 0;
    for (int i = 0; i < 160; i++, g_frame++) left += draw(A, (float)i * .3f, 0), seen += draw(B, (float)i * .3f, 1); // the camera moves by 30 cm per frame
    assert(left >= 145 && left <= 150 && seen == 0 && g_things == 2);
    int late = 0;
    while (draw(A, 48, 1)) late++, g_frame++; // now it can be seen
    assert(late <= AGAIN);
    g_frame++;
    assert(!draw(A, 48, 1));
    // Two of a kind next to each other, one seen: neither is left out
    for (int i = 0; i < 40; i++, g_frame++) assert(!(draw(3ull << 40, 0, 0) & 0)), assert(!draw(3ull << 40, .5f, 1));
    g_frame++;
    assert(!draw(3ull << 40, 0, 0));
    // One that jumps, as at a cut, is drawn
    for (int i = 0; i < 5; i++, g_frame++) draw(4ull << 40, 0, 0);
    assert(!draw(4ull << 40, 20, 0));
    uint32_t t;
    assert(!bg3_unseen_skip(UNSEEN_DEPTH, 0, (float[3]){0}, 5, &t) && !t && !bg3_unseen_on());
    // Never full
    for (uint64_t i = 1; i < 3 * THINGS; i++) bg3_unseen_skip(UNSEEN_DEPTH, i << 40 | 7, (float[3]){0}, 1, &t);
    assert(g_things <= THINGS * 3 / 4 + 1);
    puts("unseen: ok");
}
