// Leaves out what can't be seen. On the Nautiloid two thirds of the triangles in the picture belong to things without a single pixel in it, and in
// Act 3 half of them (visible.c); the game's own test against what is in front misses them. Here the graphics chip tells: around each draw of the
// G-buffer pass, which comes after a pass that has drawn the depth of the same things, there is an occlusion query. A thing without a pixel
// is left out of all three passes from then on. In every frame in which it is left out, up to 16 boxes around its parts, a little larger than
// they are, are tested against the finished depth instead (unseen_box.c). As soon as a pixel of them could be seen the thing is drawn
// again, for at least WAIT frames. The answers take two or three frames, so a thing that comes into view is late by that, less what the larger box gains.
//
//   BG3_UNSEEN=<triangles>  for things of at least so many; in turns with BG3_AB=unseen:<s>
//   BG3_UNSEEN_ALWAYS=1     also where the graphics chip isn't what the game waits for; so do BG3_AB=unseen:<s>, unless this is 0, and BG3_UNSEEN_CHECK
//   BG3_UNSEEN_COUNT=1      counts the pixels of what comes back late (for tests on the Mac)
//   BG3_UNSEEN_CHECK=1      leaves nothing out, but asks for the thing and its boxes in the same frame, and counts how often they were wrong
//                           and how many pixels would have been missing
//
// Smaller things than that are drawn without a look: asking about all of the 700 in a frame of Act 3 cost more than it saved (log 172).
// So are those drawn more than 32 at a time, those whose box can't be worked out, and what the camera is in or very close to.
//
// A thing is known by its model and how it is turned (bg3_vk_index_which), and by its place. Places count from the camera, so they move with it:
// one is taken for the same if it is within a metre, and it is only left out if all of its kind so near can't be seen.
#include "unseen.h"
#include "chip_time.h"
#include "unseen_box.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { THINGS = 1 << 13, FRAMES = 5, ASKED = 2048, WAIT = 30, SURE = 2, SUN_LOOKS = 8, WAITING = 1024 };
static const float LARGER_IN_SUN = .1f; // m; the sun's maps only move by whole texels, and nothing turns in them
static const float LARGER = .6f, CLOSE = 1; // m; with 0.3 more than 200 pixels were missing in 1% of the frames, walking on the console (log 181)
typedef struct { // what is looked at for every draw comes first, in one line of the cache
    _Alignas(64) uint64_t which;
    float place[3];
    uint32_t triangles, met, decided, wait, seen_in; // frames; wait: not left out before; seen_in: when the thing itself last had a pixel
    uint8_t unseen, does, out, passes, boxed, back, sun; // sun: in one of its maps; unseen: how often in a row, 255 at the most; back: drawn again because of its box, and not heard of since; does: UNSEEN_SKIP and so on, for this frame; out: left out, or while checking what would be
    ModelBox box;
} Thing;
static Thing g_thing[THINGS]; // open addressing; 0 stands for "not known" outside, so numbers are one higher there
static struct { VkCommandBuffer cb; uint32_t thing, from, n; } g_waiting[WAITING]; // things whose boxes are to be drawn at the end of the pass
static PlacedBox g_placed[BOXES];
static uint32_t g_waits, g_places;
static uint32_t g_things, g_frame = 1, g_life;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static VkDevice g_dev;
static VkQueryPool g_pool;
static struct { uint32_t thing, life; uint8_t box, out; } g_asked[FRAMES][ASKED];
static uint8_t g_read[FRAMES];
static uint32_t g_sun_boxes, g_sun_back; // boxes of things left out of the sun's maps, and those seen
static uint32_t g_late, g_late_pixels, g_late_most, g_back, g_boxes, g_refused; // for the log
static struct { uint32_t right, wrong, hidden, too_large; uint64_t hidden_triangles, too_large_triangles, missing_all; uint32_t missing, frames, missed, missed_200, missed_2000, missed_most; } g_check;
static uint32_t g_asks[FRAMES];
static PFN_vkCmdBeginQuery g_begin;
static PFN_vkCmdEndQuery g_end;
static PFN_vkResetQueryPool g_reset;
static PFN_vkGetQueryPoolResults g_results;
static int g_off;
static uint64_t g_left_out[UNSEEN_PASSES], g_drawn[UNSEEN_PASSES], g_untold[UNSEEN_PASSES]; // triangles, by pass

static uint64_t g_took[UNSEEN_TIMES], g_times[UNSEEN_TIMES];
void bg3_unseen_took(int what, uint64_t since) {
    __atomic_fetch_add(g_took + what, bg3_unseen_ticks() - since, __ATOMIC_RELAXED);
    __atomic_fetch_add(g_times + what, 1, __ATOMIC_RELAXED);
}
static void tell_times(uint32_t frames) {
    static const char *const name[UNSEEN_TIMES] = {"reading which", "deciding", "asking", "answers", "reset", "waiting for each other to decide", "looking at"};
    fprintf(stderr, "[unseen] work per frame:");
    for (int i = 0; i < UNSEEN_TIMES; i++) {
        const double took = (double)__atomic_exchange_n(g_took + i, 0, __ATOMIC_RELAXED), times = (double)__atomic_exchange_n(g_times + i, 0, __ATOMIC_RELAXED);
        fprintf(stderr, "%s %s %.3f ms, %.0f times", i ? ";" : "", name[i], took / 1e6 / frames, times / frames);
    }
    fprintf(stderr, "\n");
}
int bg3_unseen_wanted(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("BG3_UNSEEN"); on = e && atoi(e) > 0 ? atoi(e) : 0; }
    return on;
}
int bg3_unseen_on(void) { return g_pool && !__atomic_load_n(&g_off, __ATOMIC_RELAXED); }
static int checking(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("BG3_UNSEEN_CHECK"); on = e && atoi(e) > 0; }
    return on;
}
static int precise(void) { // BG3_UNSEEN_COUNT=1: count the pixels, for the log. Without it some drivers only say whether there are any
    static int on = -1;
    if (on < 0) { const char *e = getenv("BG3_UNSEEN_COUNT"); on = e && atoi(e) > 0; }
    return on || checking();
}
// Whether it is worth it: the work for this is done by the threads that draw, and where the game waits for these and not for the graphics
// chip it only costs (Act 3, log 182). So it is on while the chip's time is nearly that of the whole frame. Or while the game has to wait
// anyway, as when it is held at 30: then the threads have time to spare, and what the chip saves goes into a larger picture (log 187).
// Told by the thread that computes most: 9 to 12 of 33 ms on the Nautiloid, 25 to 31 in Act 3 (logs 192, 191). The game's waiting itself is
// spread over its threads; counted where it waits for the chip and the screen it was 0.3 ms per frame of these 20.
// Looked at once a second or so; between the limits it stays as it is, as it shortens the chip's time itself.
enum { LOOK = 30, ON_FROM = 92, OFF_BELOW = 80, SPARE_ON = 12000, SPARE_OFF = 8000, BUSY = 50 }; // frames, hundredths; us per frame; hundredths, less isn't worth anything
typedef struct { uint64_t chip, whole; uint32_t frames, spare; int on; } Worth;
static int worth_it(Worth *w, uint32_t chip_us, uint32_t frame_us, uint64_t (*busiest)(void)) { // busiest: how many ns that thread computed since the last look; 0: not known
    if (!chip_us || frame_us > 200000) return w->on; // not known; or loading
    w->chip += chip_us, w->whole += frame_us;
    if (++w->frames < LOOK) return w->on;
    const uint64_t part = w->chip * 100 / (w->whole + 1);
    const uint64_t computed = busiest() / 1000;
    w->spare = computed && computed < w->whole ? (uint32_t)((w->whole - computed) / w->frames) : 0;
    const uint32_t spare = part >= BUSY ? w->spare : 0;
    w->on = part >= ON_FROM || spare >= SPARE_ON ? 1 : part < OFF_BELOW && spare < SPARE_OFF ? 0 : w->on;
    w->chip = w->whole = 0, w->frames = 0;
    return w->on;
}
static int always(void) { // to measure it with BG3_AB=unseen, to check, or BG3_UNSEEN_ALWAYS=1
    static int on = -1;
    if (on < 0) { const char *e = getenv("BG3_UNSEEN_ALWAYS"), *ab = getenv("BG3_AB"); on = checking() || (e ? atoi(e) > 0 : ab && strstr(ab, "unseen")); }
    return on;
}
static void forget(void) { memset(g_thing, 0, sizeof g_thing), g_things = 0, g_waits = g_places = 0, g_life++; }
static float apart(const float *a, const float *b) {
    float sum = 0;
    for (int k = 0; k < 3; k++) sum += (a[k] - b[k]) * (a[k] - b[k]);
    return sum;
}
// Something that turns is a new thing in every frame. Those not met for a while make room, before looking for a thing gets slow.
static void tidy(void) { // with the lock, between two frames
    static Thing kept[THINGS / 2];
    uint32_t n = 0;
    for (uint32_t i = 0; i < THINGS && n < THINGS / 2; i++)
        if (g_thing[i].which && g_frame - g_thing[i].met < 120) kept[n++] = g_thing[i];
    forget(); // answers still on their way are lost, which does no harm
    for (uint32_t k = 0; k < n; k++) {
        uint32_t i = (uint32_t)(kept[k].which >> 40) % THINGS;
        while (g_thing[i].which) i = (i + 1) % THINGS;
        g_thing[i] = kept[k];
    }
    g_things = n;
}
typedef struct { float low[3], high[3]; } Bounds; // along the axes of the world, counted from the camera
static Bounds bounds_of(const PlacedBox *b) {
    Bounds to;
    for (int i = 0; i < 3; i++) {
        const float *r = b->at.row[i];
        to.low[i] = to.high[i] = r[3];
        for (int k = 0; k < 3; k++) {
            const float x = r[k] * b->low[k], y = r[k] * b->high[k];
            to.low[i] += x < y ? x : y, to.high[i] += x < y ? y : x;
        }
    }
    return to;
}
// One box in one place, `larger` metres larger on each side. part: -1 for the one around all of them
static PlacedBox place_box(const ModelBox *b, int part, const Placement *at, float larger) {
    PlacedBox to = {.at = *at};
    for (int k = 0; k < 3; k++) {
        const float size = b->high[k] - b->low[k], a = at->row[0][k], c = at->row[1][k], d = at->row[2][k], scale = sqrtf(a * a + c * c + d * d), more = scale > 1e-6f ? larger / scale : 0;
        to.low[k] = (part < 0 ? b->low[k] : b->low[k] + size * (float)b->part[part][k] / 255) - more;
        to.high[k] = (part < 0 ? b->high[k] : b->low[k] + size * (float)b->part[part][3 + k] / 255) + more;
    }
    return to;
}
static int near_box(const PlacedBox *p) {
    const Bounds b = bounds_of(p);
    int in = 1;
    for (int i = 0; i < 3; i++) in &= b.low[i] < CLOSE && b.high[i] > -CLOSE;
    return in;
}
// The boxes of a thing: those around its parts, or if it is there very often one around each.
enum { EACH = 64 };
static int parts_of(const ModelBox *b, uint32_t n) { return n * b->parts > EACH ? 0 : b->parts; }
static uint32_t place_boxes(const ModelBox *b, const Placement *at, uint32_t n, float larger, PlacedBox *to) {
    const int parts = parts_of(b, n);
    uint32_t made = 0;
    for (uint32_t m = 0; m < n; m++)
        for (int i = parts ? 0 : -1; i < parts; i++) to[made++] = place_box(b, i, at + m, larger);
    return made;
}
// A box that the camera is in, or nearly, can't be asked about: what is behind the camera isn't drawn
static int close_to_camera(const ModelBox *b, const Placement *at, uint32_t n) {
    const int parts = parts_of(b, n);
    for (uint32_t m = 0; m < n; m++) {
        PlacedBox p = place_box(b, -1, at + m, LARGER);
        if (!near_box(&p)) continue;
        if (!parts) return 1;
        for (int i = 0; i < parts; i++) {
            p = place_box(b, i, at + m, LARGER);
            if (near_box(&p)) return 1;
        }
    }
    return 0;
}
int bg3_unseen_skip(int pass, uint64_t which, const Placement *at, uint32_t n, uint32_t triangles, uint32_t *thing) {
    *thing = 0;
    if (pthread_mutex_trylock(&g_lock)) {
        const uint64_t t0 = bg3_unseen_ticks();
        pthread_mutex_lock(&g_lock);
        bg3_unseen_took(UNSEEN_T_WAIT, t0);
    }
    if (!which) {
        g_untold[pass] += triangles;
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    if (g_things > THINGS * 3 / 4) forget();
    const uint32_t start = (uint32_t)(which >> 40) % THINGS;
    const float place[3] = {which ? at->row[0][3] : 0, which ? at->row[1][3] : 0, which ? at->row[2][3] : 0};
    uint32_t i = start, best = THINGS, old = THINGS;
    float nearest = 1;
    int all = 1;
    for (; g_thing[i].which; i = (i + 1) % THINGS) {
        Thing *t = g_thing + i;
        g_times[UNSEEN_T_LOOKED]++; // things looked at
        if (t->which != which) continue;
        if (g_frame - t->met > 60) old = i;
        const float d = apart(t->place, place);
        if (!(d < 1)) continue;
        if (g_frame - t->met <= 2) all &= t->unseen >= (pass == UNSEEN_SUN ? 1 : SURE); // one that hasn't been met for long says nothing
        if (d < nearest && !(t->met == g_frame && t->passes >> pass & 1)) nearest = d, best = i; // the same pass has had this one: a twin
    }
    if (best == THINGS) {
        all = 0;
        if (old == THINGS) best = i, g_things++; // else in the place of one of its kind that wasn't met for long: same model, same box
        else best = old;
        Thing *t = g_thing + best;
        const Thing was = *t;
        *t = (Thing){.which = which, .met = g_frame, .boxed = was.boxed, .sun = pass == UNSEEN_SUN};
        t->box = was.box;
    }
    Thing *t = g_thing + best;
    if (g_frame - t->met > 2) t->unseen = 0; // it was out of the view meanwhile, and nothing is known of it
    if (t->met != g_frame) t->met = g_frame, t->passes = 0;
    t->passes |= (uint8_t)(1 << pass);
    memcpy(t->place, place, sizeof t->place), t->triangles = triangles;
    if (t->decided != g_frame) { // all passes of a frame do the same
        t->decided = g_frame, t->does = 0;
        t->out = 0;
        if (!t->boxed) t->does = t->unseen >= SURE || t->sun || checking() ? UNSEEN_WANTS_BOX : 0;
        else if (t->sun) { // what is drawn is only asked about now and then: is it hidden by now?
            t->out = (uint8_t)(all && t->unseen && !checking());
            t->does = t->out ? UNSEEN_SKIP | UNSEEN_ASK_BOX : (g_frame + best) % SUN_LOOKS ? 0 : UNSEEN_ASK_BOX;
        } else {
            const int could = all && t->unseen >= SURE && (int32_t)(g_frame - t->wait) >= 0;
            if ((could || checking()) && !close_to_camera(&t->box, at, n)) t->out = (uint8_t)could, t->does = checking() ? UNSEEN_ASK_BOX : UNSEEN_SKIP | UNSEEN_ASK_BOX;
        }
    }
    const int does = t->does;
    *thing = best + 1;
    if (does & UNSEEN_SKIP) g_left_out[pass] += triangles; else g_drawn[pass] += triangles;
    pthread_mutex_unlock(&g_lock);
    return does;
}
void bg3_unseen_box(uint32_t thing, uint64_t which, const ModelBox *box) {
    pthread_mutex_lock(&g_lock);
    Thing *t = g_thing + thing - 1;
    if (t->which == which) t->box = *box, t->boxed = 1; // else all was forgotten meanwhile
    pthread_mutex_unlock(&g_lock);
}
void bg3_unseen_instead(VkCommandBuffer cb, uint32_t thing, uint64_t which, const Placement *at, uint32_t n) {
    pthread_mutex_lock(&g_lock);
    Thing *t = g_thing + thing - 1;
    if (t->which == which && t->boxed) {
        if (g_waits < WAITING && g_places + EACH <= BOXES) {
            g_waiting[g_waits].cb = cb, g_waiting[g_waits].thing = thing, g_waiting[g_waits].from = g_places;
            g_places += g_waiting[g_waits].n = place_boxes(&t->box, at, n, t->sun ? LARGER_IN_SUN : LARGER, g_placed + g_places);
            g_waits++;
        } else t->unseen = 0; // it can't be asked about, so it is drawn from the next frame on
    }
    pthread_mutex_unlock(&g_lock);
}
void bg3_unseen_pass_end(VkCommandBuffer cb, VkPipeline last, VkBuffer vertices, VkDeviceSize at) {
    uint32_t n = 0, kept = 0, boxes = 0, *count = NULL;
    PlacedBox *box = NULL;
    pthread_mutex_lock(&g_lock);
    const uint32_t frame = g_frame, f = frame % FRAMES, first = g_asks[f];
    if (g_waits) box = malloc(g_places * sizeof *box + g_waits * sizeof *count), count = (uint32_t *)(void *)(box + g_places);
    for (uint32_t i = 0; box && i < g_waits; i++) {
        if (g_waiting[i].cb != cb) { g_waiting[kept++] = g_waiting[i]; continue; }
        if (first + n >= ASKED) { g_thing[g_waiting[i].thing - 1].unseen = 0; continue; }
        g_asked[f][first + n].thing = g_waiting[i].thing, g_asked[f][first + n].life = g_life, g_asked[f][first + n].box = 1, g_asked[f][first + n].out = g_thing[g_waiting[i].thing - 1].out;
        memcpy(box + boxes, g_placed + g_waiting[i].from, g_waiting[i].n * sizeof *box), boxes += count[n++] = g_waiting[i].n;
    }
    if (box && !(g_waits = kept)) g_places = 0;
    g_asks[f] += n;
    pthread_mutex_unlock(&g_lock);
    const int done = !n || bg3_box_draw(cb, last, vertices, at, g_pool, f * ASKED + first, n, count, box, frame);
    free(box);
    if (done) return;
    pthread_mutex_lock(&g_lock); // not possible here: these are drawn, and tried again after a while
    for (uint32_t i = 0; i < n; i++) {
        if (g_asked[f][first + i].life == g_life) g_thing[g_asked[f][first + i].thing - 1].unseen = 0, g_thing[g_asked[f][first + i].thing - 1].wait = g_frame + 20 * WAIT;
        g_asked[f][first + i].thing = 0;
    }
    g_refused += n;
    pthread_mutex_unlock(&g_lock);
}
static void answer(uint32_t thing, uint32_t life, int box, int out, uint32_t frame, uint64_t pixels) { // with the lock; out: it was left out in that frame, or would have been
    if (!thing || life != g_life) return;
    Thing *t = g_thing + thing - 1;
    if (t->sun) { // the box alone decides, looked at in the finished map: whether the thing itself had a pixel depends on what was drawn before it
        if (out) g_sun_boxes++, g_sun_back += pixels > 0;
        t->unseen = pixels ? 0 : 1;
        return;
    }
    if (box && checking()) { // the thing itself was asked about earlier in the same frame
        if (t->seen_in == frame) pixels ? g_check.right++ : g_check.wrong++;
        else if (pixels) g_check.too_large++, g_check.too_large_triangles += t->triangles;
        else g_check.hidden++, g_check.hidden_triangles += t->triangles;
    }
    if (!box && out && checking()) { // without the check nobody would know this
        if (pixels) t->seen_in = frame, g_check.missing += (uint32_t)pixels;
    } else if (box && !out) { // only the check asks for this
    } else if (box) {
        g_boxes++;
        if (pixels) t->unseen = 0, t->wait = g_frame + WAIT, t->back = 1, g_back++;
    } else {
        t->unseen = pixels ? 0 : t->unseen < 255 ? t->unseen + 1 : 255;
        if (pixels) t->seen_in = frame;
        if (t->back && pixels) { // was it missing? How much of it there is in its first picture says how much one could have noticed
            const uint32_t p = pixels < 1 << 24 ? (uint32_t)pixels : 1 << 24;
            g_late++, g_late_pixels += p, g_late_most = p > g_late_most ? p : g_late_most;
        }
        t->back = 0;
    }
}
int bg3_unseen_begin(VkCommandBuffer cb, uint32_t thing) {
    if (!thing || !g_pool) return -1;
    pthread_mutex_lock(&g_lock);
    const uint32_t f = g_frame % FRAMES, i = g_asks[f];
    if (i < ASKED) g_asks[f]++, g_asked[f][i].thing = thing, g_asked[f][i].life = g_life, g_asked[f][i].box = 0, g_asked[f][i].out = g_thing[thing - 1].out;
    pthread_mutex_unlock(&g_lock);
    if (i >= ASKED) return -1;
    g_begin(cb, g_pool, f * ASKED + i, precise() ? VK_QUERY_CONTROL_PRECISE_BIT : 0);
    return (int)(f * ASKED + i);
}
void bg3_unseen_end(VkCommandBuffer cb, int query) {
    if (query >= 0) g_end(cb, g_pool, (uint32_t)query);
}
void bg3_unseen_frame(void) {
    if (!g_pool) return;
    static struct { uint64_t pixels, there; } got[ASKED];
    static uint32_t frames, on, ages, reads, changes;
    pthread_mutex_lock(&g_lock);
    g_frame++;
    // The oldest first. The next one to be filled has to be read now, whatever is there; of the others only one that is complete.
    for (uint32_t age = FRAMES; age > 1; age--) {
        if (g_frame < age) continue;
        const uint32_t frame = g_frame - age, f = frame % FRAMES, n = g_asks[f];
        if (!n || g_read[f]) continue;
        const uint64_t t0 = bg3_unseen_ticks();
        struct { uint64_t pixels, there; } end = {0, 0};
        const int must = age == FRAMES;
        if (!must && g_asked[f][n - 1].thing) { // the last one says whether it is worth reading them all
            g_results(g_dev, g_pool, f * ASKED + n - 1, 1, sizeof end, &end, sizeof end, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
            if (!end.there) { bg3_unseen_took(UNSEEN_T_ANSWERS, t0); break; }
        }
        memset(got, 0, n * sizeof *got);
        g_results(g_dev, g_pool, f * ASKED, n, n * sizeof *got, got, sizeof *got, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        int all = 1;
        for (uint32_t i = 0; i < n; i++) all &= got[i].there || !g_asked[f][i].thing;
        if (all || must) {
            for (uint32_t i = 0; i < n; i++) if (got[i].there) answer(g_asked[f][i].thing, g_asked[f][i].life, g_asked[f][i].box, g_asked[f][i].out, frame, got[i].pixels);
            const uint32_t missing = g_check.missing;
            g_check.frames++, g_check.missing = 0, g_check.missing_all += missing, g_check.missed += missing > 0, g_check.missed_200 += missing > 200, g_check.missed_2000 += missing > 2000;
            if (missing > g_check.missed_most) g_check.missed_most = missing;
            g_read[f] = 1, ages += age - 1, reads++;
        }
        bg3_unseen_took(UNSEEN_T_ANSWERS, t0);
        if (!all && !must) break;
    }
    const uint32_t next = g_frame % FRAMES;
    if (g_asks[next]) {
        const uint64_t t1 = bg3_unseen_ticks();
        g_reset(g_dev, g_pool, next * ASKED, g_asks[next]); // only those that were used
        bg3_unseen_took(UNSEEN_T_RESET, t1);
    }
    g_asks[next] = 0, g_read[next] = 0;
    static Worth worth;
    static uint64_t last;
    const uint64_t at = os_monotonic_ns();
    uint32_t counted;
    const int off = bg3_ab_off("unseen") || !(worth_it(&worth, bg3_chip_us(&counted), (uint32_t)((at - last) / 1000), os_busiest_thread_ns) || always());
    last = at;
    if (off != g_off) forget(), __atomic_store_n(&g_off, off, __ATOMIC_RELAXED), changes++;
    static uint32_t tidied;
    if (g_things > 1000 && g_frame - tidied > 240) tidy(), tidied = g_frame;
    on += !off;
    static uint64_t told_at;
    const uint64_t now = os_monotonic_ns();
    if (++frames >= 600 || (frames >= 60 && now - told_at > 20000000000ull)) { // the Mac may need minutes for 600
        fprintf(stderr, "[unseen] on in %u of %u frames, switched %u times; the busiest thread had %.1f ms per frame to spare\n", on, frames, changes, worth.spare / 1000.), changes = 0;
        tell_times(on ? on : 1), on = 0; // per frame with this switched on
        const double drawn = (double)g_drawn[UNSEEN_PICTURE], out = (double)g_left_out[UNSEEN_PICTURE], all = drawn + out + (double)g_untold[UNSEEN_PICTURE] + 1;
        fprintf(stderr, "[unseen] left out: depth %.0f%%, picture %.0f%%, motion %.0f%% of the known triangles; picture %.0f%% of all large things (not known %.0f%%); %.1f boxes per frame, %.2f of them seen, %u refused; answers after %.1f frames; %u things\n",
                100. * (double)g_left_out[1] / (double)(g_left_out[1] + g_drawn[1] + 1), 100. * out / (out + drawn + 1), 100. * (double)g_left_out[3] / (double)(g_left_out[3] + g_drawn[3] + 1),
                100. * out / all, 100. * (double)g_untold[UNSEEN_PICTURE] / all, (double)g_boxes / frames, (double)g_back / frames, g_refused, reads ? (double)ages / reads : 0., g_things);
        fprintf(stderr, "[unseen] came back with something to see: %u in %u frames, with %.0f pixels on average and %u at the most in the first picture\n", g_late, frames, g_late ? (double)g_late_pixels / g_late : 0., g_late_most);
        const double sun = (double)(g_left_out[UNSEEN_SUN] + g_drawn[UNSEEN_SUN] + g_untold[UNSEEN_SUN]);
        if (sun > 0) fprintf(stderr, "[unseen] the sun's maps: %.0f large triangles per frame, %.0f%% left out, %.0f%% not known; %.1f boxes of such per frame, %.2f of them seen\n", sun / frames, 100 * (double)g_left_out[UNSEEN_SUN] / sun, 100 * (double)g_untold[UNSEEN_SUN] / sun, (double)g_sun_boxes / frames, (double)g_sun_back / frames);
        const double hidden = (double)(g_check.hidden_triangles + g_check.too_large_triangles);
        if (checking()) fprintf(stderr, "[unseen] check: of %u things with a pixel the boxes had none %u times; of %u without one they had some %u times, with %.0f%% of their triangles\n", g_check.right + g_check.wrong,
                                g_check.wrong, g_check.hidden + g_check.too_large, g_check.too_large, hidden ? 100 * (double)g_check.too_large_triangles / hidden : 0.);
        if (checking()) fprintf(stderr, "[unseen] check: in %u of %u frames something would have been missing, in %u more than 200 pixels, in %u more than 2000; %u at the most, %.1f per frame on average\n",
                                g_check.missed, g_check.frames, g_check.missed_200, g_check.missed_2000, g_check.missed_most, g_check.frames ? (double)g_check.missing_all / g_check.frames : 0.);
        memset(&g_check, 0, sizeof g_check);
        frames = 0, told_at = now;
        g_late = g_late_pixels = g_late_most = g_boxes = g_back = g_refused = ages = reads = g_sun_boxes = g_sun_back = 0;
        memset(g_left_out, 0, sizeof g_left_out), memset(g_drawn, 0, sizeof g_drawn), memset(g_untold, 0, sizeof g_untold);
    }
    pthread_mutex_unlock(&g_lock);
}
void bg3_unseen_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice dev) {
    if (!bg3_unseen_wanted() || g_pool) return;
    g_begin = (PFN_vkCmdBeginQuery)gdpa(dev, "vkCmdBeginQuery"), g_end = (PFN_vkCmdEndQuery)gdpa(dev, "vkCmdEndQuery");
    g_results = (PFN_vkGetQueryPoolResults)gdpa(dev, "vkGetQueryPoolResults");
    if (!(g_reset = (PFN_vkResetQueryPool)gdpa(dev, "vkResetQueryPool"))) g_reset = (PFN_vkResetQueryPool)gdpa(dev, "vkResetQueryPoolEXT");
    PFN_vkCreateQueryPool create = (PFN_vkCreateQueryPool)gdpa(dev, "vkCreateQueryPool");
    const VkQueryPoolCreateInfo q = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_OCCLUSION, .queryCount = FRAMES * ASKED};
    VkQueryPool pool = VK_NULL_HANDLE;
    const VkResult r = g_begin && g_end && g_results && g_reset && create ? create(dev, &q, NULL, &pool) : VK_ERROR_FEATURE_NOT_PRESENT;
    if (r) { fprintf(stderr, "[unseen] can't be asked for: %d\n", (int)r); return; }
    g_dev = dev;
    g_reset(dev, pool, 0, FRAMES * ASKED);
    g_pool = pool;
    fprintf(stderr, "[unseen] %s\n", checking() ? "only a check: everything is drawn" : "things without a pixel are left out as long as a box around them has none");
}
