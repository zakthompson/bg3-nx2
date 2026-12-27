#include "../runtime/src/unseen.c"
#include <assert.h>
int bg3_ab_off(const char *name) { (void)name; return 0; }
uint32_t bg3_chip_us(uint32_t *n) { return *n = 0; }
static uint64_t g_busiest; // per frame, in us
static uint64_t busiest(void) { return g_busiest * LOOK * 1000; }
static int g_can = 1, g_drawn_boxes;
static PlacedBox g_last;
int bg3_box_draw(VkCommandBuffer cb, VkPipeline last, VkBuffer vertices, VkDeviceSize at, VkQueryPool pool, uint32_t first, uint32_t n, const uint32_t *count, const PlacedBox *box, uint32_t slot) {
    (void)cb, (void)last, (void)vertices, (void)at, (void)pool, (void)first, (void)slot;
    uint32_t all = 0;
    for (uint32_t i = 0; i < n; i++) all += count[i];
    assert(all == 2 * n); // the model has two parts
    g_last = box[all - 1], g_drawn_boxes += (int)n;
    return g_can;
}
static const ModelBox BOX = {{-.5f, 0, -.5f}, {.5f, 2, .5f}, 2, {{0, 0, 0, 255, 51, 255}, {0, 51, 0, 255, 255, 255}}};
static Placement at_place(float x, float y, float z) { return (Placement){{{1, 0, 0, x}, {0, 1, 0, y}, {0, 0, 1, z}}}; }
// One thing in one frame, in all passes; whether it was left out. The answers come at once.
static int draw(uint64_t which, float x, int seen, int box_seen) {
    const Placement at = at_place(x, 0, 20);
    uint32_t a, b, c;
    const int depth = bg3_unseen_skip(UNSEEN_DEPTH, which, &at, 1, 10, &a), picture = bg3_unseen_skip(UNSEEN_PICTURE, which, &at, 1, 10, &b);
    assert(depth == picture && a == b && bg3_unseen_skip(UNSEEN_MOVED, which, &at, 1, 10, &c) == depth);
    if (picture & UNSEEN_WANTS_BOX) bg3_unseen_box(b, which, &BOX);
    if (picture & UNSEEN_ASK_BOX) {
        bg3_unseen_instead((VkCommandBuffer)8, b, which, &at, 1);
        const int before = g_drawn_boxes;
        bg3_unseen_pass_end((VkCommandBuffer)16, VK_NULL_HANDLE, VK_NULL_HANDLE, 0); // another one's pass
        assert(g_drawn_boxes == before);
        bg3_unseen_pass_end((VkCommandBuffer)8, VK_NULL_HANDLE, VK_NULL_HANDLE, 0);
        assert(g_drawn_boxes == before + 1);
        if (g_can) answer(b, g_life, 1, 1, g_frame, (uint64_t)box_seen);
    }
    if (!(picture & UNSEEN_SKIP)) answer(b, g_life, 0, 0, g_frame, (uint64_t)seen);
    g_asks[g_frame % FRAMES] = 0;
    return picture & UNSEEN_SKIP;
}
int main(void) {
    const uint64_t A = 1ull << 40, B = 2ull << 40, C = 3ull << 40, D = 4ull << 40, E = 5ull << 40;
    int left = 0, seen = 0;
    for (int i = 0; i < 160; i++, g_frame++) left += draw(A, (float)i * .3f, 0, 0), seen += draw(B, (float)i * .3f, 1, 1); // the camera moves by 30 cm per frame
    assert(left == 157 && seen == 0 && g_things == 2);
    const Bounds l = bounds_of(&g_last);
    assert(fabsf(l.low[1] - (.4f - LARGER)) < .01f && l.high[1] > 1.99f + LARGER && l.low[2] < 19.51f - LARGER); // its upper part, a little larger than that
    // Its box comes into view: drawn from the next frame on, and for a while
    assert(draw(A, 48, 0, 1)), g_frame++;
    for (int i = 0; i < WAIT; i++, g_frame++) assert(i >= WAIT - 2 || !draw(A, 48, 0, 0));
    g_frame += 3; // not met for a while: nothing is known
    assert(!draw(A, 48, 0, 0)), g_frame++;
    // Two of a kind next to each other, one seen: neither is left out
    for (int i = 0; i < 40; i++, g_frame++) draw(C, 0, 0, 0), draw(C, .5f, 1, 1);
    assert(!draw(C, 0, 0, 0) && !draw(C, .5f, 1, 1)), g_frame++;
    // One that jumps, as at a cut, is drawn
    for (int i = 0; i < 6; i++, g_frame++) draw(D, 0, 0, 0);
    assert(draw(D, 0, 0, 0)), g_frame++;
    assert(!draw(D, 20, 0, 0)), g_frame++;
    // No box can be drawn: it is drawn itself, and not tried again soon
    g_can = 0, left = 0;
    for (int i = 0; i < 100; i++, g_frame++) left += draw(E, 0, 0, 0);
    assert(left == 1 && g_refused == 1);
    g_can = 1;
    // Two of the sun's maps and the picture: each has its own answer for the same thing, and where the camera is doesn't matter to the sun. There
    // only the box is asked about, now and then while the thing is drawn, and in every frame while it isn't.
    const uint64_t F = 7ull << 40, in_one = bg3_unseen_in_map(F, 0x1000), in_two = bg3_unseen_in_map(F, 0x2000);
    assert(in_one != in_two && in_one != F && in_one == bg3_unseen_in_map(F, 0x1000) && !bg3_unseen_in_map(0, 0x1000));
    const Placement around = at_place(0, -1, 0);
    int out[3] = {0}, asked[3] = {0}, last_out = 0;
    for (int i = 0; i < 60; i++, g_frame++) {
        const uint64_t w[3] = {in_one, in_two, F};
        const int pass[3] = {UNSEEN_SUN, UNSEEN_SUN, UNSEEN_PICTURE};
        for (int k = 0; k < 3; k++) {
            uint32_t n;
            const int does = bg3_unseen_skip(pass[k], w[k], &around, 1, 10, &n);
            assert(n && g_thing[n - 1].sun == (k < 2));
            if (does & UNSEEN_WANTS_BOX) bg3_unseen_box(n, w[k], &BOX);
            if (does & UNSEEN_ASK_BOX) {
                bg3_unseen_instead((VkCommandBuffer)8, n, w[k], &around, 1);
                bg3_unseen_pass_end((VkCommandBuffer)8, VK_NULL_HANDLE, VK_NULL_HANDLE, 0);
                assert(k < 2 && fabsf(g_last.high[1] - (2 + LARGER_IN_SUN)) < .01f);
                answer(n, g_life, 1, (does & UNSEEN_SKIP) != 0, g_frame, k == 1 || i == 50), asked[k]++;
            } else answer(n, g_life, 0, 0, g_frame, k == 2 ? 0 : 1); // what the thing itself says doesn't matter to the sun
            out[k] += does & UNSEEN_SKIP;
            if (!k) assert(i != 51 || !(does & UNSEEN_SKIP)), last_out = does & UNSEEN_SKIP;
        }
        g_asks[g_frame % FRAMES] = 0;
    }
    assert(out[0] > 40 && out[0] <= 58 && last_out + (out[0] < 58) && !out[1] && !out[2]);
    assert(asked[1] >= 6 && asked[1] <= 8 && !asked[2] && g_sun_back == 1 && g_left_out[UNSEEN_SUN] == 10u * (uint32_t)out[0]);
    // The camera is in the box
    uint32_t t;
    const Placement here = at_place(0, -1, 0);
    for (int i = 0; i < 8; i++, g_frame++) {
        assert(!(bg3_unseen_skip(UNSEEN_PICTURE, 6ull << 40, &here, 1, 5, &t) & (UNSEEN_SKIP | UNSEEN_ASK_BOX)));
        bg3_unseen_box(t, 6ull << 40, &BOX), answer(t, g_life, 0, 0, g_frame, 0);
    }
    // Beside one of its parts, but in the box around all of them
    const ModelBox corner = {{0, 0, 0}, {10, 10, 10}, 2, {{0, 0, 0, 255, 13, 13}, {0, 0, 0, 13, 255, 13}}};
    const Placement in_corner = at_place(-6, -6, 0), in_part = at_place(-6, 0, 0);
    assert(!close_to_camera(&corner, &in_corner, 1) && close_to_camera(&corner, &in_part, 1));
    // Turned, twice as large, and two of them
    const ModelBox longer = {{0, 0, 0}, {3, 1, 1}, 1, {{0, 0, 0, 255, 255, 255}}};
    const Placement two[2] = {{{{0, 0, 2, 10}, {0, 2, 0, 0}, {-2, 0, 0, 0}}}, {{{1, 0, 0, -5}, {0, 1, 0, 40}, {0, 0, 1, 0}}}};
    PlacedBox made[EACH];
    assert(place_boxes(&longer, two, 2, LARGER, made) == 2);
    const Bounds b = bounds_of(made), c = bounds_of(made + 1);
    assert(fabsf(b.low[0] - (10 - LARGER)) < .01f && fabsf(b.high[0] - (12 + LARGER)) < .01f && fabsf(b.low[2] - (-6 - LARGER)) < .01f && fabsf(b.high[2] - LARGER) < .01f);
    assert(c.low[0] < -4.99f - LARGER && c.high[1] > 40.99f + LARGER);
    Placement many[UNSEEN_INSTANCES + 1]; // too many for their parts: one box each, and then being in that is close enough
    for (int i = 0; i <= UNSEEN_INSTANCES; i++) many[i] = at_place(-6, -6, 0);
    assert(place_boxes(&corner, many, UNSEEN_INSTANCES, LARGER, made) == EACH && !close_to_camera(&corner, many, UNSEEN_INSTANCES));
    assert(place_boxes(&corner, many, UNSEEN_INSTANCES + 1, LARGER, made) == UNSEEN_INSTANCES + 1 && close_to_camera(&corner, many, UNSEEN_INSTANCES + 1));
    assert(!bg3_unseen_skip(UNSEEN_DEPTH, 0, &here, 1, 5, &t) && !t && !bg3_unseen_on());
    // Tidied: what is met stays known, the rest goes
    forget();
    for (int i = 0; i < 1500; i++) bg3_unseen_skip(UNSEEN_DEPTH, (uint64_t)(i + 10) << 40 | 3, &here, 1, 1, &t);
    for (int i = 0; i < 200; i++, g_frame++) draw(A, 0, 0, 0);
    assert(g_things == 1501), tidy();
    assert(g_things == 1 && draw(A, 0, 0, 1)), g_frame++;
    assert(!draw(A, 0, 700, 0) && g_late == 1 && g_late_most == 700);
    // Only on where the graphics chip is the limit
    Worth w = {0};
    int on = 0;
    g_busiest = 27000;
    for (int i = 0; i < 100; i++) on = worth_it(&w, 24000, 31000, busiest);
    assert(!on);
    for (int i = 0; i < LOOK * 2; i++) on = worth_it(&w, 28000, 28600, busiest);
    assert(on);
    for (int i = 0; i < 100; i++) on = worth_it(&w, 26500, 30000, busiest); // it has become faster by it
    assert(on);
    for (int i = 0; i < 100; i++) on = worth_it(&w, 0, 30000, busiest), on = worth_it(&w, 20000, 3000000, busiest); // not known, and loading
    assert(on);
    for (int i = 0; i < LOOK * 2; i++) on = worth_it(&w, 23000, 31000, busiest);
    assert(!on);
    // Held at 30 by the screen the chip never takes the whole frame, but the threads have time to spare
    g_busiest = 12000;
    for (int i = 0; i < LOOK * 2; i++) on = worth_it(&w, 27000, 33300, busiest);
    assert(on);
    g_busiest = 23000;
    for (int i = 0; i < LOOK * 2; i++) on = worth_it(&w, 25000, 33300, busiest);
    assert(on);
    g_busiest = 27000; // they need it themselves
    for (int i = 0; i < LOOK * 2; i++) on = worth_it(&w, 26000, 33300, busiest);
    assert(!on);
    g_busiest = 0; // not known, as on the Mac
    for (int i = 0; i < LOOK * 2; i++) on = worth_it(&w, 26000, 33300, busiest);
    assert(!on);
    g_busiest = 5000;
    for (int i = 0; i < LOOK * 2; i++) on = worth_it(&w, 9000, 33300, busiest); // the chip has nothing to do
    assert(!on);
    // Never full
    for (uint64_t i = 1; i < 3 * THINGS; i++) bg3_unseen_skip(UNSEEN_DEPTH, i << 40 | 7, &here, 1, 1, &t);
    assert(g_things <= THINGS * 3 / 4 + 1);
    puts("unseen: ok");
}
