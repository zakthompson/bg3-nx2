// The checks for figures far from the camera: stand-ins for the game's functions with the same instructions, what the checks make
// of figures near and far, and that every register comes out as it went in.
#include "../platform/os/os.h"
#include "../runtime/src/people_distance.c"
#include <assert.h>

static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "people") && g_off; }

static uint8_t g_guest[0x1800] __attribute__((aligned(16)));
static uint64_t g_code, g_in[16], g_out[16];
static double g_vin[32][2], g_vout[32][2];
static OsCode g_place;
enum { AT_BONES = 0x40, AT_REST = 0x4000, AT_MOVE = 0x8000, SIZE = 0xc000 };

static void call(void) { // g_code with g_in and g_vin
    const uint64_t all[5] = {(uint64_t)(uintptr_t)g_in, (uint64_t)(uintptr_t)g_out, (uint64_t)(uintptr_t)g_vin, (uint64_t)(uintptr_t)g_vout, g_code};
    __asm__ volatile(
        "ldp x19, x20, [%0]\n ldp x21, x24, [%0, #16]\n ldr x25, [%0, #32]\n"
        "ldp q0, q1, [x21]\n ldp q2, q3, [x21, #32]\n ldp q4, q5, [x21, #64]\n ldp q6, q7, [x21, #96]\n"
        "ldp q8, q9, [x21, #128]\n ldp q10, q11, [x21, #160]\n ldp q12, q13, [x21, #192]\n ldp q14, q15, [x21, #224]\n"
        "ldp q16, q17, [x21, #256]\n ldp q18, q19, [x21, #288]\n ldp q20, q21, [x21, #320]\n ldp q22, q23, [x21, #352]\n"
        "ldp q24, q25, [x21, #384]\n ldp q26, q27, [x21, #416]\n ldp q28, q29, [x21, #448]\n ldp q30, q31, [x21, #480]\n"
        "ldp x0, x1, [x19]\n ldp x2, x3, [x19, #16]\n ldp x4, x5, [x19, #32]\n ldp x6, x7, [x19, #48]\n"
        "ldp x8, x9, [x19, #64]\n ldp x10, x11, [x19, #80]\n ldp x12, x13, [x19, #96]\n ldp x14, x15, [x19, #112]\n"
        "blr x25\n"
        "stp x0, x1, [x20]\n stp x2, x3, [x20, #16]\n stp x4, x5, [x20, #32]\n stp x6, x7, [x20, #48]\n"
        "stp x8, x9, [x20, #64]\n stp x10, x11, [x20, #80]\n stp x12, x13, [x20, #96]\n stp x14, x15, [x20, #112]\n"
        "stp q0, q1, [x24]\n stp q2, q3, [x24, #32]\n stp q4, q5, [x24, #64]\n stp q6, q7, [x24, #96]\n"
        "stp q8, q9, [x24, #128]\n stp q10, q11, [x24, #160]\n stp q12, q13, [x24, #192]\n stp q14, q15, [x24, #224]\n"
        "stp q16, q17, [x24, #256]\n stp q18, q19, [x24, #288]\n stp q20, q21, [x24, #320]\n stp q22, q23, [x24, #352]\n"
        "stp q24, q25, [x24, #384]\n stp q26, q27, [x24, #416]\n stp q28, q29, [x24, #448]\n stp q30, q31, [x24, #480]\n"
        : : "r"(all)
        : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x19", "x20", "x21",
          "x22", "x23", "x24", "x25", "x30", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15",
          "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31", "cc", "memory");
    assert(!memcmp(g_vin, g_vout, sizeof g_vin));
}
static void numbers(void) {
    for (int i = 0; i < 16; i++) g_in[i] = 0x1111111111111111u * (unsigned)i;
    for (int i = 0; i < 32; i++) g_vin[i][0] = i + 0.5, g_vin[i][1] = -i;
}
// The end of one of the two functions that fill a view's lists: its frame, with the view in it, is at x4.
static void ends(const View *v, uint32_t from, uint32_t size, uint32_t view) {
    uint64_t saved[6] = {3, 12, 13, 14, 15, 5}; // for x3, x12, x13, x14, x15 and x5
    memset(g_guest, 0, sizeof g_guest), memcpy(g_guest + view, &v, 8), memcpy(g_guest + size, saved, sizeof saved);
    numbers();
    g_in[4] = (uint64_t)(uintptr_t)g_guest;
    g_code = (uint64_t)(uintptr_t)g_place.exec + from, call();
    for (int i = 0; i < 16; i++) assert(g_out[i] == (i == 4 ? g_in[4] + size + 48 : i == 3 || i == 5 || i > 11 ? (uint64_t)i : g_in[i]));
}
static void bones(const View *v) { ends(v, AT_BONES + BONES_END, 0x888, 48); }
static void rest(const View *v) { ends(v, AT_REST + REST_END, 0x7f8, 8); }
// Whether the game's function went on with the figure. Its parts are in x2, the system in x7; x4 is at the address to return to.
static int moves(int client, const Picture *p) {
    static uint8_t system[0x170];
    static uint64_t stack[17];
    const void *holder = p, *parts[13] = {[2] = &holder};
    system[0x168] = (uint8_t)client, stack[16] = 0x5678;
    numbers();
    g_in[2] = (uint64_t)(uintptr_t)parts, g_in[4] = (uint64_t)(uintptr_t)(stack + 16), g_in[7] = (uint64_t)(uintptr_t)system;
    g_code = (uint64_t)(uintptr_t)g_place.exec + AT_MOVE, call();
    for (int i = 0; i < 16; i++) assert(i == 0 || i == 4 || g_out[i] == g_in[i]);
    assert(g_out[4] == (uint64_t)(uintptr_t)(stack + 17)); // the address is taken from there either way
    if (g_out[0] == g_in[0]) return 0;
    assert(g_out[0] == 0x99 && stack[10] == g_in[3] && stack[11] == g_in[12] && stack[12] == g_in[13] && stack[13] == g_in[14] && stack[14] == g_in[15] && stack[15] == g_in[5]);
    return 1;
}
// Whether a figure is left out of the picture. It has to be moved all the same: scenes wait for those who are to play in them.
static int left_out(const Picture *p) {
    const uint32_t before = g_figures_out;
    assert(moves(1, p));
    return g_figures_out != before;
}
typedef union { Picture p; uint64_t of[0x100 / 8]; } Thing; // a part of a figure, or a piece of one
static Thing part(float x, float tall, const Thing *above) {
    Thing t = {.p = {.at = {x, 10, 100}, .least = {x, 10, 100}, .greatest = {x + 1, 10 + tall, 101}}};
    t.of[0] = above ? 0x147aae090 : 0x147abb540, t.of[0xc8 / 8] = (uint64_t)(uintptr_t)above;
    return t;
}
static Thing piece(const Thing *part) {
    Thing t = {.of = {[0] = 0x147abb100, [0x90 / 8] = (uint64_t)(uintptr_t)part}};
    return t;
}

int main(void) {
    static uint8_t meta[HEADER + 4 * sizeof(Fn)];
    const Fn f[4] = {{0x140001000, 0, 0}, {MOVE, AT_MOVE, 0}, {REST, AT_REST, 0}, {BONES, AT_BONES, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    assert(!os_code_alloc(&g_place, SIZE));
    uint8_t *const code = g_place.rw;
    const uint32_t none = 0xd503201f, ret = 0xd65f03c0; // nop
    for (int i = 0; i < SIZE; i += 4) memcpy(code + i, &none, 4);
    const uint64_t runs = (uint64_t)(uintptr_t)g_place.exec;
    const struct { uint32_t at; const void *is; size_t size; } needs[5] = {{AT_BONES, bones_start, sizeof bones_start}, {AT_BONES + BONES_END, bones_end, 16},
        {AT_REST, rest_start, sizeof rest_start}, {AT_REST + REST_END, rest_end, 16}, {AT_MOVE, move_start, sizeof move_start}};
    for (int i = 0; i < 5; i++) memcpy(code + needs[i].at, needs[i].is, needs[i].size);
    memcpy(code + AT_BONES + BONES_END + 16, &ret, 4), memcpy(code + AT_REST + REST_END + 16, &ret, 4);
    // The second function's start, up to where it has put the view: x0 is what is in its frame by then.
    const uint32_t begun[] = {0xd11fe084 /* sub x4, x4, #0x7f8 */, 0xf9400480 /* ldr x0, [x4, #8] */, 0xa8c17bfd /* ldp x29, x30, [sp], #16 */, ret};
    memcpy(code + AT_REST + 16, begun, sizeof begun);
    const uint32_t moved[] = {0x9102e084 /* add x4, x4, #0xb8 */, 0xd2801320 /* mov x0, #0x99 */, 0xa8c13083 /* ldp x3, x12, [x4], #16 */,
                              0xa8c1388d /* ldp x13, x14, [x4], #16 */, 0xa8c1148f /* ldp x15, x5, [x4], #16 */, 0xf8408490 /* ldr x16, [x4], #8 */,
                              0xa8c17bfd /* ldp x29, x30, [sp], #16 */, ret};
    memcpy(code + AT_MOVE + sizeof move_start, moved, sizeof moved);

    static uint8_t before[SIZE];
    memcpy(before, code, SIZE);
    assert(!bg3_people_code(meta, 4, code, SIZE, runs)); // nobody asked for it
    setenv("BG3_PEOPLE_DISTANCE", "0", 1), assert(!bg3_people_code(meta, 4, code, SIZE, runs));
    setenv("BG3_PEOPLE_DISTANCE", "30", 1);
    assert(!bg3_people_code(meta, 3, code, SIZE, runs) && !bg3_people_code(meta, 4, code, AT_MOVE, runs)); // a function is missing
    assert(!memcmp(before, code, SIZE));
    for (int i = 0; i < 5; i++) { // or something else is there
        uint8_t *last = code + needs[i].at + needs[i].size - 4;
        memcpy(last, &none, 4), assert(!bg3_people_code(meta, 4, code, SIZE, runs));
        memcpy(last, before + (last - code), 4), assert(!memcmp(before, code, SIZE));
    }
    assert(bg3_people_code(meta, 4, code, SIZE, runs));
    assert(!os_code_seal(&g_place));

    // Two figures with a body and something held, 10 and 31 m from the camera, a tall one, and a wall as far away.
    const Thing close = part(110, 2, NULL), body = part(110, 2, &close), distant = part(131, 2, NULL), arm = part(131, 1, &distant), sword = part(131, 1, &arm);
    const Thing large = part(131, 8, NULL), wall = part(131, 2, NULL), stranger = {.of = {[0] = 0x147000000, [0x90 / 8] = 1, [0xc8 / 8] = 1}};
    const Thing pieces[5] = {piece(&body), piece(&sword), piece(&wall), piece(&distant), piece(NULL)};
    const uint64_t *of[2][8];
    List parts = {of[0], 8, 0}, cut = {of[1], 8, 0};
    List *lists[16] = {[5] = &parts, [4] = &cut};
    View view = {.at = {100, 10, 100}, .lists = lists};
#define FILL (parts.n = 7, memcpy(of[0], ((const uint64_t *[]){close.of, body.of, distant.of, arm.of, sword.of, wall.of, stranger.of}), 56), \
              cut.n = 6, memcpy(of[1], ((const uint64_t *[]){pieces[0].of, pieces[1].of, pieces[2].of, pieces[3].of, stranger.of, pieces[4].of}), 48))
    assert(moves(1, &close.p) && moves(1, &distant.p) && g_figures == 2 && !g_figures_out); // no camera yet
    FILL, bones(&view), rest(&view), assert(parts.n == 7 && cut.n == 6 && g_things == 13 && !g_things_out);
    assert(!left_out(&close.p) && left_out(&distant.p) && !left_out(&large.p) && g_figures == 5 && g_figures_out == 1);
    assert(moves(0, &distant.p) && moves(1, NULL) && g_figures == 5); // the server's, and one without a picture
    bones(&view), assert(parts.n == 4 && of[0][0] == close.of && of[0][1] == body.of && of[0][2] == wall.of && of[0][3] == stranger.of && cut.n == 6);
    rest(&view), assert(cut.n == 4 && of[1][0] == pieces[0].of && of[1][1] == pieces[2].of && of[1][2] == stranger.of && of[1][3] == pieces[4].of);
    assert(g_things == 26 && g_things_out == 5);
    bones(NULL), rest(NULL); // a view that never came to be

    numbers();
    g_in[4] = (uint64_t)(uintptr_t)(g_guest + 0x1000), g_code = runs + AT_REST, call();
    assert(g_out[0] == g_in[6] && g_out[4] == g_in[4] - 48 - 0x7f8); // the view is in the frame from the start
    for (int i = 1; i < 16; i++) assert(i == 4 || g_out[i] == g_in[i]);

    view.at[0] = 160, rest(&view), assert(moves(1, &close.p) && moves(1, &distant.p)); // another camera that is near it
    view.at[0] = 100;
    // From 50 m above, as in the view from above: the one below the camera stays, the other goes.
    view.at[1] = 60, bg3_people_frame(), bg3_people_frame(), bg3_people_frame(), rest(&view);
    assert(!left_out(&close.p) && left_out(&distant.p));
    view.at[1] = 10, bg3_people_frame(), bg3_people_frame(), bg3_people_frame(), rest(&view);
    for (int i = 0; i < 3; i++) bg3_people_frame(), rest(&view);
    FILL, bones(&view), assert(parts.n == 7); // what was noted is forgotten
    assert(left_out(&distant.p)), bones(&view), assert(parts.n == 4); // and that camera is gone
    bg3_people_frame(), FILL, bones(&view), assert(parts.n == 4); // the last frame's still count
    g_off = 1, bg3_people_frame(), FILL, bones(&view), rest(&view), assert(parts.n == 7 && cut.n == 6 && moves(1, &distant.p));
    g_off = 0, bg3_people_frame(), rest(&view), assert(left_out(&distant.p));
    g_still = 1, assert(!moves(1, &distant.p) && moves(1, &close.p)), g_still = 0; // only to measure
    static char many[SLOTS * 2][64];
    int room = 0;
    for (int i = 0; i < SLOTS * 2; i++) room += note(many[i]);
    assert(room > SLOTS / 2 && room < SLOTS); // a full table says so, and such a figure is moved and drawn
    int there = 0;
    for (int i = 0; i < SLOTS * 2; i++) there += noted(many[i]);
    assert(there == room);
    for (int i = 6; i < 300; i++) bg3_people_frame();
    assert(!g_things && !g_things_out && !g_figures && !g_figures_out && !noted(many[0])); // told and begun again
    puts("ok");
}
