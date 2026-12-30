// The choice of the size to draw at: with a chip whose time goes by a third with the pixels, as measured.
#include "../runtime/src/render_size.c"
#include <assert.h>
#include <sys/mman.h>
volatile uint64_t bg3_world_frames, bg3_played_from;
uint32_t bg3_chip_us(uint32_t *n) { *n = 0; return 0; }

static uint32_t chip(const RenderSize *r, double at_360) { // its time at the size drawn now, if it takes `at_360` ms at 640x360
    const double p = (double)pixels(r->step[r->at]) / 230400.0;
    return (uint32_t)(at_360 * (1 + (p - 1) * 0.31) * 1000);
}
static int run(RenderSize *r, double ms, int frames, int *least) { // how often the size changed
    int changes = 0;
    for (int i = 0; i < frames; i++) {
        const int was = r->at;
        changes += bg3_render_next(r, chip(r, ms)) != was;
        if (least && r->at < *least) *least = r->at;
    }
    return changes;
}
// One size that never changes, as the launcher offers: the view was made with the game's own factor, so it is to be asked for once; and again docked
static uint8_t windows_[64], view_[64], settings_[128];
static uint8_t *views_[1] = {view_};
static uint32_t *drawn_ = (uint32_t *)(view_ + DRAWN), *output_ = (uint32_t *)(view_ + OUTPUT);
static int frames(int n, int follows) { // how often a size is asked for
    int asked = 0;
    for (int i = 0; i < n; i++) {
        Resize r;
        bg3_world_frames++;
        if (!bg3_render_size(windows_, &r)) continue;
        assert(r.view == view_ && r.width == output_[0] && r.height == output_[1]), asked++;
        const float f = *(float *)(uintptr_t)(g_moved + FACTORS);
        if (follows) drawn_[0] = (uint32_t)((float)output_[0] / f), drawn_[1] = (uint32_t)((float)output_[1] / f);
    }
    return asked;
}
static void one_size(void) {
    const uint64_t from = FACTORS_1 & ~0xffffull;
    uint8_t *room = mmap(NULL, SETTINGS + 0x10000 - from, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    assert(room != MAP_FAILED);
    g_moved = (uint64_t)(uintptr_t)room - from;
    memcpy(room + (FACTORS - from), (float[]){1.5f, 1.7f, 2, 3, 1.2f}, 20), memcpy(room + (FACTORS_1 - from), (float[]){1.3f, 1.5f, 1.7f, 2}, 16);
    const uint64_t s = (uint64_t)(uintptr_t)settings_, v = (uint64_t)(uintptr_t)views_;
    memcpy(room + (SETTINGS - from), &s, 8), memcpy(windows_ + VIEWS, &v, 8), windows_[HOW_MANY] = 1, settings_[UPSCALER] = 2;
    output_[0] = 1280, output_[1] = 720, drawn_[0] = 853, drawn_[1] = 480;
    assert(bg3_render_read("600:28/720:27", g_size));
    assert(!frames(100, 1)); // behind the loading screen nothing is changed
    bg3_played_from = 100;
    assert(frames(500, 1) == 1 && drawn_[0] == 1066 && drawn_[1] == 600);
    bg3_render_docked = 1, output_[0] = 1920, output_[1] = 1080, drawn_[0] = 1600, drawn_[1] = 900;
    assert(frames(500, 1) == 1 && drawn_[0] == 1280 && drawn_[1] == 720);
    bg3_render_docked = 0, output_[0] = 1280, output_[1] = 720, drawn_[0] = 853, drawn_[1] = 480;
    assert(frames(500, 0) <= 2); // a view that doesn't follow isn't asked in every frame
}
int main(void) {
    RenderSize two[2];
    assert(!bg3_render_read("", two) && !bg3_render_read("2,1,0", two) && !bg3_render_read("0,1:29", two) && !bg3_render_read("2,5:29", two) && !bg3_render_read("480,721:29", two) && !bg3_render_read("600,540:29", two) && !bg3_render_read("2,:29", two) && !bg3_render_read("2:29x", two) && !bg3_render_read("2:1", two));
    assert(bg3_render_read("2,1,0:29", two) && two[0].steps == 3 && two[0].step[0] == 360 && two[0].step[2] == 480 && two[0].budget_us == 29000 && two[0].at == 0);
    assert(two[1].steps == 3 && two[1].budget_us == 29000); // docked the same, if nothing else is said
    assert(bg3_render_read("2,1,0:28/0,4:30.5", two) && two[0].steps == 3 && two[0].budget_us == 28000 && two[1].steps == 2 && two[1].step[1] == 600 && two[1].budget_us == 30500);
    assert(!bg3_render_read("2:28/", two) && !bg3_render_read("2:28/0:29/4:30", two) && bg3_render_read("2,1,0:29", two));
    // An easy place: up to the largest within seconds, and it stays
    assert(run(&two[0], 15, 300, NULL) == 1 && two[0].at == 2 && !run(&two[0], 15, 5000, NULL));
    // One long frame, or one now and then, changes nothing
    for (int i = 0; i < 40; i++) bg3_render_next(&two[0], 60000), assert(!run(&two[0], 15, 20, NULL));
    // A heavy place: down to the smallest within less than a second, and it stays there
    assert(run(&two[0], 28, 30, NULL) <= 2 && two[0].at == 0 && !run(&two[0], 28, 5000, NULL));
    // Too heavy even for the smallest: nothing more to be done
    assert(!run(&two[0], 45, 2000, NULL) && two[0].at == 0);
    // At every load it comes to rest, and changes rarely until then
    for (double ms = 10; ms < 35; ms += 0.1) {
        bg3_render_read("2,1,0,4:29", two);
        assert(run(&two[0], ms, 600, NULL) <= 5 && run(&two[0], ms, 1800, NULL) == 0);
        if (two[0].at) assert(chip(&two[0], ms) <= 29000);
    }
    // A load that swings around what the next size needs: not up and down all the time. A minute has 1800 frames
    for (double mid = 14; mid < 30; mid += 0.5) {
        bg3_render_read("2,1,0,4:29", two);
        int changes = 0;
        for (int i = 0; i < 1800; i++) {
            const int was = two[0].at;
            const double ms = mid + 4 * ((i / 45) % 2 ? 1 : -1) * ((i * 7919) % 100) / 100.0; // 1.5 s heavier, 1.5 s lighter, uneven
            changes += bg3_render_next(&two[0], chip(&two[0], ms)) != was;
        }
        assert(changes <= 16);
    }
    // The player's default: never below the first, up to the whole output where that fits, and at once
    assert(bg3_render_read("480,540,600,660,720:28", two) && two[0].steps == 5);
    assert(run(&two[0], 12, 300, NULL) == 1 && two[0].step[two[0].at] == 720);
    int least = 9;
    assert(run(&two[0], 40, 300, &least) <= 3 && two[0].step[two[0].at] == 480 && !least);
    for (double ms = 10; ms < 35; ms += 0.1) {
        bg3_render_read("480,540,600,660,720:28", two);
        assert(run(&two[0], ms, 900, NULL) <= 4 && run(&two[0], ms, 1800, NULL) == 0 && (!two[0].at || chip(&two[0], ms) <= 28000));
    }
    for (int i = 0; i < 5; i++) { // the game rounds down
        const int high = two[0].step[i];
        const float f = bg3_render_factor(high, 720), docked = bg3_render_factor(high, 1080);
        assert((int)(720 / f) == high && (int)(1280 / f) == high * 16 / 9 && (int)(1080 / docked) == high && (int)(1920 / docked) == high * 16 / 9);
    }
    assert(turns("5:0,2") && g_turns.n == 2 && g_turns.high[1] == 360 && !turns("5:0,") && !turns("0:1") && !turns("5"));
    one_size();
    puts("render_size: ok");
    return 0;
}
