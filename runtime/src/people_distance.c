// The game draws the people of the level as far as the picture reaches, and lets them cast shadows. It even moves the bones of
// those that no view has: it can spare that, but its people ask to be moved always. In Act 3, standing in the Lower City, about
// 120 people were moved in every frame while 5 were to be seen. This leaves out what is beyond a distance from the camera.
//
//   BG3_PEOPLE_DISTANCE=<metres>  how far people are drawn and moved; 0 or unset: as far as the game wants.
//                                 With BG3_AB=people:<seconds> in turns with the game's own way.
//
// 1. Moving: a check at the start of the game's function for one figure. If the figure is far, the check notes it and leaves the
//    function as the game itself does with figures that needn't move. The server's own figures aren't touched.
// 2. Drawing: for every view (the picture, the sun's shadows, ...) the game fills lists of what is to be seen. A figure is a tree:
//    a root, and below it body, hair, clothes and what it holds. Some lists have these parts themselves, that of the picture has
//    pieces that name their part. When the lists are full, a check takes out whatever leads up to a figure noted by 1.
//
// So a figure is either drawn and moved, or neither. Walls and the like are in the same lists, but no figure is above them.
// Figures are people and animals, but also some things that can move. What is larger than TALL stays, as it would be missed.
// There can be several cameras, such as that of the character sheet; the nearest one of the last frames counts.
#include "people_distance.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, CAMERAS = 16, SLOTS = 1024 };
static const float TALL = 5; // metres
// (rdi: the objects of the level, rsi: the view whose lists to fill). Their frames hold the view; the second leaves at once,
// before it puts it there, when nothing is to be drawn, so it is put there at its start.
static const uint64_t BONES = 0x1428b1130, REST = 0x1428ac670;
enum { BONES_END = 0x2be0, REST_END = 0x2268 };
static const uint32_t bones_end[4] = {0x91222084 /* add x4, x4, #0x888 */, 0xa8c13083 /* ldp x3, x12, [x4], #16 */,
                                      0xa8c1388d /* ldp x13, x14, [x4], #16 */, 0xa8c1148f /* ldp x15, x5, [x4], #16 */};
static const uint32_t rest_end[4] = {0x911fe084 /* add x4, x4, #0x7f8 */, 0xa8c13083, 0xa8c1388d, 0xa8c1148f};
static const uint64_t MOVE = 0x1424a1140; // (rdi: the system, rsi: the world, rdx: the figure's parts)
#define SAVES 0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */, \
              0xa9bf388d /* stp x13, x14, [x4, #-16]! */, 0xa9bf3083 /* stp x3, x12, [x4, #-16]! */
static const uint32_t bones_start[8] = {SAVES, 0xd1222084 /* sub x4, x4, #0x888 */, 0x394020f6, 0x710002df, 0xf9001886 /* str x6, [x4, #48] */};
static const uint32_t rest_start[5] = {SAVES, 0xd11fe084 /* sub x4, x4, #0x7f8 */};
static const uint32_t move_start[5] = {SAVES, 0xd102e084 /* sub x4, x4, #0xb8 */};

uint64_t bg3_people_bones_on, bg3_people_rest_begin_on, bg3_people_rest_on, bg3_people_move_on;
volatile float bg3_people_far; // squared; 0: off just now
static float g_far;
static struct { float at[CAMERAS][3]; uint32_t n; } g_cameras[3]; // where the views of the last frames were; one of the three is being filled
static const void *g_noted[3][SLOTS]; // the roots of the figures left out in the last frames, by hash
static uint32_t g_now, g_lock;
static uint32_t g_things, g_things_out, g_figures, g_figures_out;
extern char bg3_people_bones_hook[], bg3_people_rest_begin_hook[], bg3_people_rest_hook[], bg3_people_move_hook[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define LOAD(r, s) "adrp x16, _" s "@PAGE\n ldr " r ", [x16, _" s "@PAGEOFF]\n"
#else
#define SYM(s) s
#define LOAD(r, s) "adrp x16, " s "\n ldr " r ", [x16, :lo12:" s "]\n"
#endif
// The game's registers are in x0 to x15 and v0 to v15, of which a C function may change most; so all are kept. x16, x17, x22
// and x23 are the translator's own and free here.
#define KEEP                                                                                                                       \
    "sub sp, sp, #656\n"                                                                                                           \
    "stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n stp x8, x9, [sp, #64]\n"           \
    "stp x10, x11, [sp, #80]\n stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n str x30, [sp, #128]\n"                         \
    "stp q0, q1, [sp, #144]\n stp q2, q3, [sp, #176]\n stp q4, q5, [sp, #208]\n stp q6, q7, [sp, #240]\n"                          \
    "stp q8, q9, [sp, #272]\n stp q10, q11, [sp, #304]\n stp q12, q13, [sp, #336]\n stp q14, q15, [sp, #368]\n"                    \
    "stp q16, q17, [sp, #400]\n stp q18, q19, [sp, #432]\n stp q20, q21, [sp, #464]\n stp q22, q23, [sp, #496]\n"                  \
    "stp q24, q25, [sp, #528]\n stp q26, q27, [sp, #560]\n stp q28, q29, [sp, #592]\n stp q30, q31, [sp, #624]\n"
#define BRING_BACK                                                                                                                 \
    "ldp q0, q1, [sp, #144]\n ldp q2, q3, [sp, #176]\n ldp q4, q5, [sp, #208]\n ldp q6, q7, [sp, #240]\n"                          \
    "ldp q8, q9, [sp, #272]\n ldp q10, q11, [sp, #304]\n ldp q12, q13, [sp, #336]\n ldp q14, q15, [sp, #368]\n"                    \
    "ldp q16, q17, [sp, #400]\n ldp q18, q19, [sp, #432]\n ldp q20, q21, [sp, #464]\n ldp q22, q23, [sp, #496]\n"                  \
    "ldp q24, q25, [sp, #528]\n ldp q26, q27, [sp, #560]\n ldp q28, q29, [sp, #592]\n ldp q30, q31, [sp, #624]\n"                  \
    "ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n ldp x8, x9, [sp, #64]\n"           \
    "ldp x10, x11, [sp, #80]\n ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n ldr x30, [sp, #128]\n"                         \
    "add sp, sp, #656\n"
#define ENTRY(name) ".p2align 4\n.globl " SYM(name) "\n" SYM(name) ":\n"
#define SAVE_AS_THERE "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n"
#define LISTS(name, size, view, which, on)                                                                                         \
    ENTRY(name) LOAD("w17", "bg3_people_far") "cbz w17, 1f\n" KEEP "ldr x0, [x4, #" view "]\n mov w1, #" which "\n"               \
    "bl " SYM("bg3_people_lists") "\n" BRING_BACK                                                                                  \
    "1: add x4, x4, #" size "\n ldp x3, x12, [x4], #16\n ldp x13, x14, [x4], #16\n ldp x15, x5, [x4], #16\n"                       \
    LOAD("x16", on) "br x16\n"
__asm__(".text\n"
        LISTS("bg3_people_bones_hook", "0x888", "48", "0", "bg3_people_bones_on")
        LISTS("bg3_people_rest_hook", "0x7f8", "8", "1", "bg3_people_rest_on")
        ENTRY("bg3_people_rest_begin_hook") SAVE_AS_THERE "sub x16, x4, #0x7f0\n str x6, [x16]\n"
        LOAD("x16", "bg3_people_rest_begin_on") "br x16\n"

        ".p2align 4\n.globl " SYM("bg3_people_move_hook") "\n" SYM("bg3_people_move_hook") ":\n"
        LOAD("w17", "bg3_people_far")
        "cbz w17, 1f\n"
        "ldrb w17, [x7, #0x168]\n cbz w17, 1f\n"                          // the server's figures have no pictures
        "ldr x17, [x2, #0x10]\n cbz x17, 1f\n ldr x17, [x17]\n cbz x17, 1f\n" // nor have some others
        KEEP
        "mov x0, x17\n"
        "bl " SYM("bg3_people_rests") "\n"
        "mov w17, w0\n"
        BRING_BACK
        "cbz w17, 1f\n"
        "ldr x16, [x4], #8\n mov w17, #0\n ret\n" // as the game's functions return
        "1: stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n"
        LOAD("x16", "bg3_people_move_on")
        "br x16\n");

typedef struct { uint8_t a[0x18]; float at[3]; uint8_t b[0x1c]; float least[3], greatest[3]; } Picture; // the root of a figure
typedef struct { const uint64_t **of; uint32_t room, n; } List;
typedef struct { uint8_t a[0x28]; float at[3]; uint8_t b[12]; List *const *lists; } View; // `at`: the camera, for shadows too
_Static_assert(__builtin_offsetof(View, lists) == 0x40 && __builtin_offsetof(Picture, least) == 0x40, "");

static float apart(const float *a, const float *b) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}
// The console never interrupts a thread for one of lower priority, so whoever holds this may get to run only while the others sleep.
static void lock(void) {
    for (int tries = 0; __atomic_exchange_n(&g_lock, 1, __ATOMIC_ACQUIRE); tries++)
        if (tries > 200) os_sleep_ns(20000);
}
static void camera(const float *at) {
    lock();
    const uint32_t now = g_now, n = g_cameras[now].n;
    uint32_t i = 0;
    while (i < n && memcmp(g_cameras[now].at[i], at, 12)) i++;
    if (i == n && n < CAMERAS) memcpy(g_cameras[now].at[n], at, 12), __atomic_store_n(&g_cameras[now].n, n + 1, __ATOMIC_RELEASE);
    __atomic_store_n(&g_lock, 0, __ATOMIC_RELEASE);
}
static uint32_t slot(const void *root) { return (uint32_t)(((uint64_t)(uintptr_t)root >> 6) * 0x9e3779b97f4a7c15u >> 54); }
static int note(const void *root) {
    const void **of = g_noted[__atomic_load_n(&g_now, __ATOMIC_ACQUIRE)];
    for (uint32_t i = slot(root), tries = 0; tries < 64; tries++, i = (i + 1) % SLOTS) {
        const void *there = NULL;
        if (__atomic_compare_exchange_n(&of[i], &there, root, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) || there == root) return 1;
    }
    return 0;
}
static int noted(const void *root) {
    for (int s = 0; s < 3; s++)
        for (uint32_t i = slot(root), tries = 0; tries < 64; tries++, i = (i + 1) % SLOTS) {
            const void *there = __atomic_load_n(&g_noted[s][i], __ATOMIC_ACQUIRE);
            if (there == root) return 1;
            if (!there) break;
        }
    return 0;
}
// The root of the tree that something in a list belongs to; NULL if it is of a kind unknown here. The kinds are vtables.
static const void *root(const uint64_t *of) {
    static const uint64_t piece[] = {0x147ab9cd8, 0x147abb100, 0x147ad9c68, 0x147abafc8}, part[] = {0x147aae090, 0x147abb540, 0x147ad8c40};
    if (*of == piece[0] || *of == piece[1] || *of == piece[2] || *of == piece[3]) of = (const uint64_t *)of[0x90 / 8];
    for (int up = 0; of && (*of == part[0] || *of == part[1] || *of == part[2]); up++) {
        const uint64_t *above = (const uint64_t *)of[0xc8 / 8];
        if (!above || up == 8) return of;
        of = above;
    }
    return NULL;
}
// Takes the noted figures out of a view's full lists: the parts (rest: 0), or the pieces, and the parts of cloth and a third kind.
__attribute__((used)) void bg3_people_lists(const View *v, int rest) {
    if (!v || !v->lists) return;
    camera(v->at);
    uint32_t all = 0, out = 0;
    for (int i = rest; i < (rest ? 4 : 1); i++) {
        List *l = v->lists[(const int[]){5, 4, 6, 14}[i]];
        if (!l || !l->of) continue;
        uint32_t n = 0;
        for (uint32_t k = 0; k < l->n; k++) {
            if (k + 8 < l->n) __builtin_prefetch(l->of[k + 8]);
            const void *r = root(l->of[k]);
            if (!r || !noted(r)) l->of[n++] = l->of[k];
        }
        all += l->n, out += l->n - n, l->n = n;
    }
    __atomic_fetch_add(&g_things, all, __ATOMIC_RELAXED), __atomic_fetch_add(&g_things_out, out, __ATOMIC_RELAXED);
}
// Whether a figure is to be left out.
__attribute__((used)) int bg3_people_rests(const Picture *p) {
    const float far = bg3_people_far;
    int cameras = 0, near = 0;
    for (int s = 0; s < 3; s++) {
        const uint32_t n = __atomic_load_n(&g_cameras[s].n, __ATOMIC_ACQUIRE);
        for (uint32_t i = 0; i < n; i++) cameras++, near |= !(apart(p->at, g_cameras[s].at[i]) > far);
    }
    int rests = far > 0 && cameras && !near;
    for (int a = 0; a < 3; a++) rests &= p->greatest[a] - p->least[a] < TALL;
    rests = rests && note(p);
    __atomic_fetch_add(&g_figures, 1, __ATOMIC_RELAXED), __atomic_fetch_add(&g_figures_out, (uint32_t)rests, __ATOMIC_RELAXED);
    return rests;
}

static void jump(uint8_t *from, const char *to) {
    const uint32_t code[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t at = (uint64_t)(uintptr_t)to;
    memcpy(from, code, 8), memcpy(from + 8, &at, 8);
}
int bg3_people_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_PEOPLE_DISTANCE");
    const float metres = e ? strtof(e, NULL) : 0;
    if (!(metres > 0)) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    static const uint64_t va[3] = {BONES, REST, MOVE};
    uint64_t at[3];
    int found = 0;
    for (uint32_t i = 0; i < fns; i++)
        for (int k = 0; k < 3; k++)
            if (f[i].va == va[k]) at[k] = f[i].off, found |= 1 << k;
    if (found != 7 || at[0] + BONES_END + 16 > code_size || at[1] + REST_END + 16 > code_size || at[2] + sizeof move_start > code_size ||
        memcmp(code + at[0], bones_start, sizeof bones_start) || memcmp(code + at[0] + BONES_END, bones_end, sizeof bones_end) ||
        memcmp(code + at[1], rest_start, sizeof rest_start) || memcmp(code + at[1] + REST_END, rest_end, sizeof rest_end) ||
        memcmp(code + at[2], move_start, sizeof move_start)) {
        fprintf(stderr, "[people] the game's code isn't what was expected; people stay as they were\n");
        return 0;
    }
    bg3_people_bones_on = runs_at + at[0] + BONES_END + 16, bg3_people_rest_on = runs_at + at[1] + REST_END + 16;
    bg3_people_rest_begin_on = runs_at + at[1] + 16, bg3_people_move_on = runs_at + at[2] + 16, bg3_people_far = g_far = metres * metres;
    jump(code + at[0] + BONES_END, bg3_people_bones_hook), jump(code + at[1] + REST_END, bg3_people_rest_hook);
    jump(code + at[1], bg3_people_rest_begin_hook), jump(code + at[2], bg3_people_move_hook);
    fprintf(stderr, "[people] beyond %g m of the camera they are neither drawn nor moved\n", metres);
    return 1;
}
void bg3_people_frame(void) {
    static uint32_t frame, on;
    if (!(g_far > 0)) return;
    const int off = bg3_ab_off("people");
    bg3_people_far = off ? 0 : g_far, on += !off;
    lock();
    const uint32_t next = (g_now + 1) % 3;
    __atomic_store_n(&g_cameras[next].n, 0, __ATOMIC_RELEASE);
    for (int i = 0; i < SLOTS; i++) __atomic_store_n(&g_noted[next][i], NULL, __ATOMIC_RELAXED);
    __atomic_store_n(&g_now, next, __ATOMIC_RELEASE);
    __atomic_store_n(&g_lock, 0, __ATOMIC_RELEASE);
    if (++frame % 300) return;
    const double n = on ? on : 1;
    const uint32_t figures = __atomic_exchange_n(&g_figures, 0, __ATOMIC_RELAXED), still = __atomic_exchange_n(&g_figures_out, 0, __ATOMIC_RELAXED);
    const uint32_t things = __atomic_exchange_n(&g_things, 0, __ATOMIC_RELAXED), out = __atomic_exchange_n(&g_things_out, 0, __ATOMIC_RELAXED);
    if (on) fprintf(stderr, "[people] per frame: %.1f figures to move, %.1f of them left out for their distance; %.1f things in the lists of all views, %.1f left out with them\n",
                    figures / n, still / n, things / n, out / n);
    on = 0;
}
