// Of the jobs that GameThread waits for, the longest records the draws of the sun's second shadow map, on one thread. This lets
// several do it.
//
//   BG3_SHADOW_PARTS=<2 to 5>  into how many parts at most. With BG3_AB=parts:<seconds> in turns with the game's own way.
//                              1 changes nothing, but measures these jobs.
//   BG3_SHADOW_EMPTY=<bits>    only for measuring what a cache of shadows could bring at most: 1 nothing is drawn into the near map, 2 nothing into
//                              the far one. With BG3_AB=nonear/nofar:<seconds> in turns. The picture is wrong then.
//
// The game can do this itself, but only for its fourth shadow map, and we draw two (BG3_SUN_CASCADES=2, tweaks.c). Its object for
// the sun's shadows has a list of eight jobs. Each has the number of its map and of its part:
//
//     map   0 1 2 3 3 3 3 3
//     part  0 0 0 0 1 2 3 4
//
// It adds them to the groups of their maps, waits for them and sends what they recorded, always in the order of this list and up
// to the first job whose map isn't drawn. A job first works out how many parts its map is worth, and records nothing if its own
// isn't among them. Else it takes its share of the map's list of draws and sorts only that. Part 0 clears the map, the others add
// to it. Each job has commands and a buffer for its objects of its own, only that part 0 uses the buffer that belongs to the map.
//
// So with two maps the last six jobs never run. This gives the last four the map 1 and puts them behind its first job:
//
//     map   0 1 1 1 1 1 2 3
//     part  0 0 1 2 3 4 0 0
//
// A job's time goes by how many different models it draws, as it draws the same ones at once. Several parts have the same model, and
// the first part has the most different ones, so five parts take a third to two fifths of the time of the whole, not a fifth.
// They also hold each other up at the lock of vk_index.c: use this with BG3_QUICK_BIND=1.
//
// Everything else is up to the game, as it is with four maps. It is done where the game is about to add the jobs of a frame: then
// those of the last one are over and sent. How many parts there are is worked out in the jobs, where the game does it for its
// fourth map. All parts of a frame come to the same number, as the list of draws is complete by then.
#include "shadow_parts.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, JOBS = 8, MAPS = 5, WORTH = 100 }; // a part has at least so many draws
static const uint64_t ADDS = 0x142935d60;    // (rdi: the sun's shadows) what adds the jobs
static const uint64_t RECORDS = 0x142450db0; // (rdi: the job)
enum { COUNTED = 0xe0 };                     // in the latter: here it knows the number of parts
#define SAVES 0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */, \
              0xa9bf388d /* stp x13, x14, [x4, #-16]! */, 0xa9bf3083 /* stp x3, x12, [x4, #-16]! */
static const uint32_t adds_start[5] = {SAVES, 0xd111a084 /* sub x4, x4, #0x468 */};
static const uint32_t records_start[17] = {SAVES, 0xd102a084 /* sub x4, x4, #0xa8 */, 0x914008fc /* add x28, x7, #2, lsl #12 */,
    0x3945c396 /* ldrb w22, [x28, #0x170] */, 0x710002df /* cmp w22, #0 */, 0xf94004e8 /* ldr x8, [x7, #8] */, 0xaa0703e3 /* mov x3, x7 */,
    0x54001141 /* b.ne */, 0xf950a069 /* ldr x9, [x3, #0x2140] */, 0xb9a16860 /* ldrsw x0, [x3, #0x2168] */, 0x580045a1 /* ldr x1 */,
    0x8b000d3c /* add x28, x9, x0, lsl #3 */, 0xf950c38e /* ldr x14, [x28, #0x2180] */, 0xb8607825 /* ldr w5, [x1, x0, lsl #2] */};
static const uint32_t counted[4] = {0xb9616c76 /* ldr w22, [x3, #0x216c] */, 0x6b0502df /* cmp w22, w5 */, 0x54000a4a /* b.ge +0x148 */, 0x9100c06f /* add x15, x3, #0x30 */};

typedef struct Sun Sun;
typedef struct {
    uint64_t kind;
    uint8_t a[0x2138];
    Sun *of;
    uint64_t buffer; // for its objects; NULL: that of the map
    uint8_t b[0x18];
    int32_t map, part;
    uint8_t lamps; // another kind, with the shadows of lamps
} Job;
typedef struct { uint8_t a[0x4f4]; uint32_t n; } Map; // n: draws
struct Sun {
    uint8_t a[0x2140];
    Job *job[JOBS];
    Map *map[4];
    uint8_t b[0x4e8];
    int32_t maps; // how many are drawn
};
_Static_assert(__builtin_offsetof(Job, of) == 0x2140 && __builtin_offsetof(Job, map) == 0x2168 && __builtin_offsetof(Job, lamps) == 0x2170, "");
_Static_assert(__builtin_offsetof(Sun, job) == 0x2140 && __builtin_offsetof(Sun, map) == 0x2180 && __builtin_offsetof(Sun, maps) == 0x2688, "");
static const uint64_t JOB = 0x147abc8f0; // the kind of these jobs
static const int8_t was_map[JOBS] = {0, 1, 2, 3, 3, 3, 3, 3}, was_part[JOBS] = {0, 0, 0, 0, 1, 2, 3, 4};

extern uint64_t g_bg3_moved;
uint64_t bg3_parts_adds_on, bg3_parts_records_on, bg3_parts_counted_on, bg3_parts_none;
uint64_t bg3_parts_most; // how many parts at most
static int g_most, g_off, g_told, g_empty, g_empty_now;
static struct { uint32_t n; uint64_t draws, ns, longest; } g_did[MAPS][JOBS]; // by map and part; the last map: the lamps
static uint32_t g_changed; // times the list was put in the other order
extern char bg3_parts_adds_hook[], bg3_parts_records_hook[], bg3_parts_counted_hook[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define LOAD(r, s) "adrp x16, _" s "@PAGE\n ldr " r ", [x16, _" s "@PAGEOFF]\n"
#else
#define SYM(s) s
#define LOAD(r, s) "adrp x16, " s "\n ldr " r ", [x16, :lo12:" s "]\n"
#endif
// The game's registers are in x0 to x15 and v0 to v15, of which a C function may change most; so all are kept. x16, x17, x22
// and x23 are the translator's own and free here. When a function returns, x16 is the address and w17 whether all went well.
#define KEEP                                                                                                                       \
    "sub sp, sp, #672\n"                                                                                                           \
    "stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n stp x8, x9, [sp, #64]\n"           \
    "stp x10, x11, [sp, #80]\n stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n str x30, [sp, #128]\n"                         \
    "stp q0, q1, [sp, #144]\n stp q2, q3, [sp, #176]\n stp q4, q5, [sp, #208]\n stp q6, q7, [sp, #240]\n"                          \
    "stp q8, q9, [sp, #272]\n stp q10, q11, [sp, #304]\n stp q12, q13, [sp, #336]\n stp q14, q15, [sp, #368]\n"                    \
    "stp q16, q17, [sp, #400]\n stp q18, q19, [sp, #432]\n stp q20, q21, [sp, #464]\n stp q22, q23, [sp, #496]\n"                  \
    "stp q24, q25, [sp, #528]\n stp q26, q27, [sp, #560]\n stp q28, q29, [sp, #592]\n stp q30, q31, [sp, #624]\n str x16, [sp, #656]\n str x17, [sp, #664]\n"
#define BRING_BACK                                                                                                                 \
    "ldp q0, q1, [sp, #144]\n ldp q2, q3, [sp, #176]\n ldp q4, q5, [sp, #208]\n ldp q6, q7, [sp, #240]\n"                          \
    "ldp q8, q9, [sp, #272]\n ldp q10, q11, [sp, #304]\n ldp q12, q13, [sp, #336]\n ldp q14, q15, [sp, #368]\n"                    \
    "ldp q16, q17, [sp, #400]\n ldp q18, q19, [sp, #432]\n ldp q20, q21, [sp, #464]\n ldp q22, q23, [sp, #496]\n"                  \
    "ldp q24, q25, [sp, #528]\n ldp q26, q27, [sp, #560]\n ldp q28, q29, [sp, #592]\n ldp q30, q31, [sp, #624]\n ldr x16, [sp, #656]\n ldr x17, [sp, #664]\n" \
    "ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n ldp x8, x9, [sp, #64]\n"           \
    "ldp x10, x11, [sp, #80]\n ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n ldr x30, [sp, #128]\n"                         \
    "add sp, sp, #672\n"
#define ENTRY(name) ".p2align 4\n.globl " SYM(name) "\n" SYM(name) ":\n"
#define SAVE_AS_THERE "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n"
__asm__(".text\n"
        ENTRY("bg3_parts_adds_hook") KEEP "mov x0, x7\n bl " SYM("bg3_parts_order") "\n" BRING_BACK SAVE_AS_THERE
        LOAD("x16", "bg3_parts_adds_on") "br x16\n"

        // Around the whole job, to measure it. The game's function comes back to the second half.
        ENTRY("bg3_parts_records_hook") "stp x29, x30, [sp, #-32]!\n"
        KEEP "mov x0, x7\n bl " SYM("bg3_parts_begins") "\n str x0, [sp, #672+16]\n" BRING_BACK
        "adr x30, 1f\n" SAVE_AS_THERE LOAD("x16", "bg3_parts_records_on") "br x16\n"
        "1:\n" KEEP "ldr x0, [sp, #672+16]\n bl " SYM("bg3_parts_ends") "\n" BRING_BACK "ldp x29, x30, [sp], #32\n ret\n"

        // x3: the job, x9: the sun's shadows, x14: the map, w5: the number of parts as the game has it. Only with map 1, and only if the
        // third in the list is of map 1, too.
        ENTRY("bg3_parts_counted_hook")
        "ldr w22, [x3, #0x2168]\n cmp w22, #1\n b.ne 1f\n"
        "ldr x23, [x9, #0x2150]\n ldr w23, [x23, #0x2168]\n cmp w23, #1\n b.ne 1f\n"
        "ldr w22, [x14, #0x4f4]\n mov w23, #100\n udiv w22, w22, w23\n" // WORTH
        LOAD("x23", "bg3_parts_most")
        "cmp w22, w23\n csel w22, w22, w23, lo\n cmp w22, #1\n csinc w5, w22, wzr, hi\n"
        "1: ldr w22, [x3, #0x216c]\n cmp w22, w5\n b.ge 2f\n add x15, x3, #0x30\n" LOAD("x16", "bg3_parts_counted_on") "br x16\n"
        "2: " LOAD("x16", "bg3_parts_none") "br x16\n");
_Static_assert(WORTH == 100, "the number in the check");

// The list as the game made it (1), as this makes it (2), or neither (0).
static int order(const Sun *s) {
    for (int i = 0; i < JOBS; i++) {
        const Job *j = s->job[i];
        if (!j || j->kind != JOB + g_bg3_moved || j->of != s || j->lamps) return 0;
    }
    int first = 1, second = 1;
    for (int i = 0; i < JOBS; i++) {
        const Job *j = s->job[i];
        const int own = i < 2 ? i : i < 6 ? i + 2 : i - 4; // its place in the game's list, if it is in ours
        first &= j->map == was_map[i] && j->part == was_part[i] && !j->buffer == !j->part;
        second &= j->map == (i < 6 ? !!i : was_map[own]) && j->part == was_part[own] && !j->buffer == !j->part;
    }
    return first ? 1 : second ? 2 : 0;
}
__attribute__((used)) void bg3_parts_order(Sun *s) {
    if (!s) return;
    const int is = order(s), want = g_most > 1 && s->maps == 2 && !__atomic_load_n(&g_off, __ATOMIC_RELAXED) ? 2 : 1;
    if (!is) {
        if (!__atomic_exchange_n(&g_told, 1, __ATOMIC_RELAXED)) fprintf(stderr, "[parts] the jobs for the sun's shadows aren't what was expected; they stay as they were\n");
        return;
    }
    if (is == want) return;
    Job *j[JOBS];
    memcpy(j, s->job, sizeof j);
    for (int i = 2; i < JOBS; i++) {
        const int own = i < 6 ? i + 2 : i - 4;
        if (want == 2) s->job[i] = j[own];
        else s->job[own] = j[i];
    }
    for (int i = 4; i < JOBS; i++) (want == 2 ? j[i] : s->job[i])->map = want == 2 ? 1 : 3;
    __atomic_fetch_add(&g_changed, 1, __ATOMIC_RELAXED);
}
static __thread struct { uint32_t map, part, draws; } g_at;
__attribute__((used)) uint64_t bg3_parts_begins(const Job *j) {
    g_at.map = j->lamps ? MAPS - 1 : (uint32_t)j->map < MAPS - 1 ? (uint32_t)j->map : 0, g_at.part = (uint32_t)j->part % JOBS;
    // Every part empties it before it looks at the list, so all of them find it empty
    if (!j->lamps && (uint32_t)j->map < 2 && __atomic_load_n(&g_empty_now, __ATOMIC_RELAXED) >> j->map & 1) __atomic_store_n(&j->of->map[j->map]->n, 0, __ATOMIC_RELAXED);
    g_at.draws = j->lamps || (uint32_t)j->map >= MAPS - 1 ? 0 : j->of->map[j->map]->n;
    return os_monotonic_ns();
}
__attribute__((used)) void bg3_parts_ends(uint64_t since) {
    const uint64_t ns = os_monotonic_ns() - since;
    __atomic_fetch_add(&g_did[g_at.map][g_at.part].n, 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_did[g_at.map][g_at.part].draws, g_at.draws, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_did[g_at.map][g_at.part].ns, ns, __ATOMIC_RELAXED);
    if (ns > __atomic_load_n(&g_did[g_at.map][g_at.part].longest, __ATOMIC_RELAXED)) __atomic_store_n(&g_did[g_at.map][g_at.part].longest, ns, __ATOMIC_RELAXED);
}

static void jump(uint8_t *from, const char *to) {
    const uint32_t code[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t at = (uint64_t)(uintptr_t)to;
    memcpy(from, code, 8), memcpy(from + 8, &at, 8);
}
int bg3_shadow_parts_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_SHADOW_PARTS");
    const int most = e ? atoi(e) : 0;
    if (!e || !*e || !most) return 0;
    if (most < 1 || most > 5) {
        fprintf(stderr, "[parts] BG3_SHADOW_PARTS=%s isn't 1 to 5; the sun's shadows stay as they were\n", e);
        return 0;
    }
    const char *empty = getenv("BG3_SHADOW_EMPTY");
    g_empty = empty ? atoi(empty) & 3 : 0;
    if (g_empty) fprintf(stderr, "[parts] ONLY FOR MEASURING: the sun's shadow maps stay empty (%d)\n", g_empty);
    const Fn *f = (const Fn *)(meta + HEADER);
    uint64_t adds = 0, records = 0;
    int found = 0;
    for (uint32_t i = 0; i < fns; i++) {
        if (f[i].va == ADDS) adds = f[i].off, found |= 1;
        if (f[i].va == RECORDS) records = f[i].off, found |= 2;
    }
    if (found != 3 || adds + sizeof adds_start > code_size || records + COUNTED + 0x150 > code_size || memcmp(code + adds, adds_start, sizeof adds_start) ||
        memcmp(code + records, records_start, sizeof records_start) || memcmp(code + records + COUNTED, counted, sizeof counted)) {
        fprintf(stderr, "[parts] the game's code isn't what was expected; the sun's shadows stay as they were\n");
        return 0;
    }
    bg3_parts_adds_on = runs_at + adds + 16, bg3_parts_records_on = runs_at + records + 16;
    bg3_parts_counted_on = runs_at + records + COUNTED + 16, bg3_parts_none = runs_at + records + COUNTED + 8 + 0x148;
    bg3_parts_most = (uint64_t)(g_most = most);
    jump(code + adds, bg3_parts_adds_hook), jump(code + records, bg3_parts_records_hook);
    if (most > 1) jump(code + records + COUNTED, bg3_parts_counted_hook);
    fprintf(stderr, most > 1 ? "[parts] up to %d threads record the sun's second shadow map\n" : "[parts] only measures the jobs of the shadow maps\n", most);
    return 1;
}
void bg3_shadow_parts_frame(void) {
    static uint32_t frame;
    if (!g_most) return;
    __atomic_store_n(&g_off, bg3_ab_off("parts"), __ATOMIC_RELAXED);
    if (g_empty) __atomic_store_n(&g_empty_now, g_empty & ~(bg3_ab_off("nonear") | bg3_ab_off("nofar") << 1), __ATOMIC_RELAXED);
    if (++frame % 300) return;
    char text[900];
    int l = snprintf(text, sizeof text, "[parts] 300 frames, the order changed %u times; map.part: jobs, draws of the map, ms on average (at most):", __atomic_exchange_n(&g_changed, 0, __ATOMIC_RELAXED));
    for (int m = 0; m < MAPS; m++)
        for (int p = 0; p < JOBS; p++) {
            const uint32_t n = __atomic_exchange_n(&g_did[m][p].n, 0, __ATOMIC_RELAXED);
            const uint64_t draws = __atomic_exchange_n(&g_did[m][p].draws, 0, __ATOMIC_RELAXED), ns = __atomic_exchange_n(&g_did[m][p].ns, 0, __ATOMIC_RELAXED);
            const uint64_t longest = __atomic_exchange_n(&g_did[m][p].longest, 0, __ATOMIC_RELAXED);
            if (n && l < (int)sizeof text - 80)
                l += m == MAPS - 1 ? snprintf(text + l, sizeof text - (size_t)l, " lamps: %u, %.2f (%.1f);", n, ns / 1e6 / n, longest / 1e6)
                                   : snprintf(text + l, sizeof text - (size_t)l, " %d.%d: %u, %.0f, %.2f (%.1f);", m, p, n, (double)draws / n, ns / 1e6 / n, longest / 1e6);
        }
    fprintf(stderr, "%s\n", text);
}
