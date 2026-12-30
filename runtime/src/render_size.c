// The game draws the world at a part of the output's size, and an upscaler makes the picture from it. Which part is one byte of its settings
// (FSR2Mode, with FSR 1 another one, FSR1Mode), a number in a small table of factors: 1.5, 1.7, 2, 3 and 1.2 for FSR 2, 1.3, 1.5, 1.7 and 2 for FSR 1.
// It has no size that follows the load, but its options menu can change the byte while the game runs: 143ed63b0 then sets the new size
// and marks the images of that size as out of date. This does the same, at the same place: at the start of 1436682f0, where the game
// takes over changes of its windows once per frame, before it begins with the frame. The byte always says 1.5, and in its place in the table is
// what is wanted just now. So every size is possible, and the same ones with both upscalers. How sharp textures are goes by the same number.
//
// Sizes are heights, 480 for 853x480; the output is 1280x720, docked 1920x1080 (BG3_DOCKED_OUTPUT). Each change costs one or two long frames, as the images of the old size are made anew;
// so it doesn't creep up in steps, but goes to the largest size that fits.
//
//   BG3_RENDER_SIZE=<height>[,<height>…]:<ms>    the size follows the graphics chip's time per frame, so that it stays under so many ms;
//                                                smallest size first, for example 480,540,600:28
//                                                After a / the same for docked, for example 480:28/480,600:27
//                                                0 to 4 are what the game's modes were: 480, 423, 360, 540 and 600
//   BG3_RENDER_DOCKED=<height>[,<height>…]:<ms>  docked instead of what BG3_RENDER_SIZE says for that (an option of its own in the launcher)
//   BG3_RENDER_TURNS=<seconds>:<height>[,<height>…]  goes through these, for trying out what a change costs
#include "render_size.h"
#include "chip_time.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64 };
static const uint64_t WINDOWS = 0x1436682f0, RESIZE = 0x143ed63b0, SETTINGS = 0x147d6b180;
// By how much each mode is smaller than the output. Read by 1475e7060 and 1475e7000 (how sharp textures are), and by 1475e6fc0 and 1474440f0
static const uint64_t FACTORS = 0x141e959f8, FACTORS_1 = 0x141b6da60;
enum { VIEWS = 0x18, HOW_MANY = 0x24 };                       // of what WINDOWS gets
enum { DRAWN = 0x18, OUTPUT = 0x20, KIND = 0x38 };            // of a view: two sizes; kind 2 has no size of its own to draw at
enum { UPSCALER = 0x77, FSR1_MODE = 0x78, FSR2_MODE = 0x79 }; // of the settings; upscaler 1: FSR 1, 2: FSR 2
enum { OURS = 0, OURS_1 = 1 };                                // the modes whose factor is ours; both are 1.5 in the game
static const uint32_t windows_code[4] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */, 0xa9bf388d /* stp x13, x14 */, 0xa9bf3083 /* stp x3, x12 */};
static const uint32_t resize_code[3] = {0xa9bf7bfd, 0xa9bf3c8e /* stp x14, x15, [x4, #-16]! */, 0xa9bf348c /* stp x12, x13 */};
uint64_t bg3_render_go_on, bg3_render_resize; // where WINDOWS goes on, and RESIZE
static uint64_t g_moved;
extern volatile uint64_t bg3_world_frames, bg3_played_from; // those with the world in them; the first that is played (pad.c)
static struct { int seconds, n, high[8]; } g_turns;
static RenderSize g_size[2]; // in handheld mode and docked
int bg3_render_docked;        // set by the platform; 1: docked, with the clocks of that
extern char bg3_render_size_hook[];

static uint8_t *ptr(const uint8_t *p, uint32_t at) { uint64_t v; memcpy(&v, p + at, 8); return (uint8_t *)(uintptr_t)v; }
static uint32_t at32(const uint8_t *p, uint32_t at) { uint32_t v; memcpy(&v, p + at, 4); return v; }

static uint64_t pixels(int high) { return (uint64_t)high * (uint64_t)high * 16 / 9; }
static int height(long m) { // 0: none
    static const int mode[] = {480, 423, 360, 540, 600};
    return m >= 0 && m < 5 ? mode[m] : m >= 240 && m <= 720 ? (int)m : 0;
}
enum { CALM = 90, LONGEST = 1440, SOON = 180, OVER = 6 };
static int read_one(const char *s, RenderSize *r) {
    char *end = (char *)(uintptr_t)s;
    memset(r, 0, sizeof *r);
    do {
        const char *from = end + (r->steps > 0);
        const int high = height(strtol(from, &end, 10));
        if (end == from || !high || r->steps == BG3_SIZES) return 0;
        if (r->steps && high <= r->step[r->steps - 1]) return 0;
        r->step[r->steps++] = high;
    } while (*end == ',');
    if (*end != ':') return 0;
    const double ms = strtod(end + 1, &end);
    if ((*end && *end != '/') || ms < 5 || ms > 100) return 0;
    r->budget_us = (uint32_t)(ms * 1000), r->wait = CALM;
    return 1;
}
int bg3_render_read(const char *s, RenderSize r[2]) {
    const char *docked = strchr(s, '/');
    if (docked && strchr(docked + 1, '/')) return 0;
    return read_one(s, &r[0]) && read_one(docked ? docked + 1 : s, &r[1]);
}
// What a frame that took `us` would take at another size. Measured with handheld clocks in Act 3: 853x480 took 1.24 times as long as 640x360,
// so at 640x360 31% of the time goes by the pixels
static uint32_t at_size(uint64_t us, int now, int then) { return (uint32_t)(us * (69 * pixels(360) + 31 * pixels(then)) / (69 * pixels(360) + 31 * pixels(now))); }
static int go(RenderSize *r, int to) { return r->over = r->calm = r->most = r->since = r->heavy_n = 0, r->heavy = 0, r->at = to; }
int bg3_render_next(RenderSize *r, uint32_t us) {
    if (r->since < 1u << 20) r->since++;
    if (r->since <= 4) return r->at; // frames that were still drawn at the size before
    // One long frame alone changes nothing; one that is far too long counts more.
    if (us > r->budget_us) r->over += us > r->budget_us + r->budget_us / 5 ? 2 : 1, r->heavy += us, r->heavy_n++;
    else if (r->over && !--r->over) r->heavy = 0, r->heavy_n = 0;
    int up = 0;
    if (r->at + 1 < r->steps) {
        const uint32_t larger = at_size(us, r->step[r->at], r->step[r->at + 1]);
        if (larger < r->budget_us) r->calm++, r->most = us > r->most ? us : r->most;
        else if (larger > r->budget_us + r->budget_us / 10 || r->calm < 10) r->calm = r->most = 0;
        else r->calm -= 10;
        up = r->calm >= r->wait;
    }
    if (r->over >= OVER && r->at > 0) {
        r->wait = r->since < SOON ? (r->wait * 2 < LONGEST ? r->wait * 2 : LONGEST) : r->wait;
        const uint32_t mean = (uint32_t)(r->heavy / r->heavy_n);
        int to = r->at - 1;
        while (to > 0 && at_size(mean, r->step[r->at], r->step[to]) > r->budget_us) to--;
        return go(r, to);
    }
    if (up) {
        int to = r->at + 1;
        while (to + 1 < r->steps && at_size(r->most, r->step[r->at], r->step[to + 1]) < r->budget_us) to++;
        return go(r, to);
    }
    if (r->over > OVER) r->over = OVER;
    if (r->since > 1800 && r->wait > CALM) r->wait = CALM, r->since = SOON; // a minute at one size: another place
    return r->at;
}

// How long the frames around a change take
static void note(uint64_t now) {
    static uint64_t last;
    static uint32_t since = 1000, was[6];
    if (now == 0) { since = 0; return; } // changed just now
    const uint32_t us = last ? (uint32_t)((now - last) / 1000) : 0;
    last = now;
    if (since < 1000 && ++since <= 12) {
        static char text[256];
        static int n;
        if (since == 1) {
            n = snprintf(text, sizeof text, "[render] frames before:");
            for (int i = 0; i < 6; i++) n += snprintf(text + n, sizeof text - (size_t)n, " %.1f", was[i] / 1000.0);
            n += snprintf(text + n, sizeof text - (size_t)n, "; since:");
        }
        n += snprintf(text + n, sizeof text - (size_t)n, " %.1f", us / 1000.0);
        if (since == 12) fprintf(stderr, "%s ms\n", text);
    }
    memmove(was, was + 1, sizeof was - sizeof *was), was[5] = us;
}
typedef struct { uint8_t *view; uint64_t width, height; } Resize; // of the output
static float bg3_render_factor(int high, int out) { return high >= out ? 1 : (float)out / ((float)high + 0.01f); } // the game rounds down, and 1280 / (720 / 600.) may be 1066.99
static int g_high, g_out; // what the factors say now, and for which output; 0: what the game has
static int factor(int high, int out) { // 0: it can't be set
    static int fits = -1;
    float *two = (float *)(uintptr_t)(g_moved + FACTORS), *one = (float *)(uintptr_t)(g_moved + FACTORS_1);
    if (fits < 0) {
        fits = two[0] == 1.5f && two[1] == 1.7f && two[2] == 2.0f && one[0] == 1.3f && one[1] == 1.5f && one[2] == 1.7f;
        if (!fits) fprintf(stderr, "[render] the factors aren't what was expected; the size stays\n");
    }
    if (!fits) return 0;
    two[OURS] = one[OURS_1] = bg3_render_factor(high, out), g_high = high, g_out = out;
    return 1;
}
__attribute__((used)) int bg3_render_size(const uint8_t *windows, Resize *out) { // 1: RESIZE is to be called with *out
    const uint64_t now = os_monotonic_ns();
    if (!g_high) factor((g_turns.n ? g_turns.high : g_size[__atomic_load_n(&bg3_render_docked, __ATOMIC_RELAXED) != 0].step)[0], 720); // before anything is drawn
    note(now);
    uint8_t *settings = ptr((const uint8_t *)(uintptr_t)(g_moved + SETTINGS), 0), *views = ptr(windows, VIEWS);
    if (!settings || (settings[UPSCALER] != 1 && settings[UPSCALER] != 2) || !views || !at32(windows, HOW_MANY)) return 0;
    uint8_t *view = ptr(views, 0);
    if (!view || at32(view, KIND) == 2 || !at32(view, OUTPUT)) return 0;
    // Behind a loading screen the world only opens once all is ready, and a change of the size starts that again.
    static uint64_t world;
    const uint64_t was = world;
    world = bg3_world_frames;
    if (!bg3_played_from || world < bg3_played_from + 60 || world == was) return 0;
    int high;
    if (g_turns.n) high = g_turns.high[now / 1000000000 / (uint64_t)g_turns.seconds % (uint64_t)g_turns.n];
    else {
        static uint32_t seen;
        uint32_t n;
        const uint32_t us = bg3_chip_us(&n);
        RenderSize *size = &g_size[__atomic_load_n(&bg3_render_docked, __ATOMIC_RELAXED) != 0];
        if (n != seen) seen = n, bg3_render_next(size, us);
        high = size->step[size->at];
    }
    static uint32_t drawn;
    if (drawn != at32(view, DRAWN)) drawn = at32(view, DRAWN), fprintf(stderr, "[render] %.2f s: drawn at %ux%u\n", (double)now / 1e9, drawn, at32(view, DRAWN + 4));
    const int one = settings[UPSCALER] == 1;
    uint8_t *at = &settings[one ? FSR1_MODE : FSR2_MODE];
    const uint8_t ours = one ? OURS_1 : OURS;
    const int whole = (int)at32(view, OUTPUT + 4);
    // The factor was set before anything was drawn, but the view may be older than that: a size that never changes was never taken over (logs 619, 620:
    // 600 and 540 chosen, 480 drawn). So what is drawn counts, too. Asked for once each: a view that doesn't follow isn't asked in every frame.
    static int asked, asked_out;
    const int is = (int)at32(view, DRAWN + 4), right = (is >= high - 1 && is <= high + 1) || (asked == high && asked_out == whole);
    if (*at == ours && g_high == high && g_out == whole && right) return 0;
    if (!factor(high, whole)) return 0;
    asked = high, asked_out = whole;
    *at = ours;
    *out = (Resize){view, at32(view, OUTPUT), at32(view, OUTPUT + 4)};
    note(0);
    return 1;
}
#ifdef __APPLE__
#define SYM(s) "_" s
#define ADDR(r, s) "adrp " r ", _" s "@PAGE\n add " r ", " r ", _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define ADDR(r, s) "adrp " r ", " s "\n add " r ", " r ", :lo12:" s "\n"
#endif
// The game's registers are in x0 to x15, x4 is its stack; at the beginning of a function nothing is in its v0 to v15. A function of the
// game takes its return address from the game's stack, but goes back by x30. Its stack must be a multiple of 16 before the call.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_render_size_hook") "\n" SYM("bg3_render_size_hook") ":\n"
        "sub sp, sp, #176\n stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n stp x8, x9, [sp, #64]\n"
        "stp x10, x11, [sp, #80]\n stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n str x30, [sp, #128]\n"
        "mov x0, x7\n add x1, sp, #144\n bl " SYM("bg3_render_size") "\n cbz w0, 1f\n"
        "ldr x4, [sp, #32]\n ldp x7, x6, [sp, #144]\n ldr x2, [sp, #160]\n str xzr, [x4, #-16]!\n"
        ADDR("x16", "bg3_render_resize") "ldr x16, [x16]\n blr x16\n"
        "1: ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n ldp x8, x9, [sp, #64]\n"
        "ldp x10, x11, [sp, #80]\n ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n ldr x30, [sp, #128]\n add sp, sp, #176\n"
        ADDR("x16", "bg3_render_go_on") "ldr x16, [x16]\n"
        "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n br x16\n");

static int turns(const char *s) {
    char *end;
    g_turns.n = 0, g_turns.seconds = (int)strtol(s, &end, 10);
    if (g_turns.seconds < 1 || *end != ':') return 0;
    while ((*end == ':' || *end == ',') && g_turns.n < 8) {
        const char *from = end + 1;
        const int high = height(strtol(from, &end, 10));
        if (end == from || !high) return 0;
        g_turns.high[g_turns.n++] = high;
    }
    return !*end && g_turns.n;
}
int bg3_render_size_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at, uint64_t moved) {
    const char *e = getenv("BG3_RENDER_TURNS"), *z = getenv("BG3_RENDER_SIZE");
    if ((!e || !*e) && (!z || !*z)) return 0;
    if (e && *e ? !turns(e) : !bg3_render_read(z, g_size)) return fprintf(stderr, "[render] can't read %s\n", e && *e ? "BG3_RENDER_TURNS" : "BG3_RENDER_SIZE"), 0;
    const char *docked = getenv("BG3_RENDER_DOCKED");
    if (docked && *docked && !(e && *e)) {
        RenderSize r;
        if (strchr(docked, '/') || !read_one(docked, &r)) fprintf(stderr, "[render] can't read BG3_RENDER_DOCKED\n");
        else g_size[1] = r;
    }
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t windows = 0, resize = 0;
    int found = 0;
    for (uint32_t i = 0; i < fns; i++) {
        if (f[i].va == WINDOWS) windows = f[i].off, found |= 1;
        if (f[i].va == RESIZE) resize = f[i].off, found |= 2;
    }
    if (found != 3 || windows + 16 > code_size || resize + 12 > code_size || memcmp(code + windows, windows_code, 16) || memcmp(code + resize, resize_code, 12))
        return fprintf(stderr, "[render] the code isn't what was expected; the size stays (found %d)\n", found), 0;
    g_moved = moved, bg3_render_go_on = runs_at + windows + 16, bg3_render_resize = runs_at + resize;
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t at = (uint64_t)(uintptr_t)bg3_render_size_hook;
    memcpy(code + windows, jump, 8), memcpy(code + windows + 8, &at, 8);
    fprintf(stderr, "[render] the size at which the world is drawn can change\n");
    return 1;
}
