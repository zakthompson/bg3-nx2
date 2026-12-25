// The sun's second shadow map in parts: the order of the jobs, which of them record how much, that every draw is in exactly one of
// them, and that every register comes out as it went in. With stand-ins for the game's functions with the same instructions.
#include "../platform/os/os.h"
#include "../runtime/src/shadow_parts.c"
#include <assert.h>

uint64_t g_bg3_moved;
static int g_ab_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "parts") && g_ab_off; }

enum { AT_ADDS = 0x40, AT_RECORDS = 0x4000, SIZE = 0x8000 };
static OsCode g_place;
static uint64_t g_code, g_in[16], g_out[16], g_stack[0x400], g_returned[2]; // the address it went back to, and whether all went well
static double g_vin[32][2], g_vout[32][2];
static int32_t g_table[4] = {1, 1, 1, 5}; // the game's: parts of each map at most

static void call(void) { // g_code with g_in and g_vin; w17 is what the game's functions return in it
    const uint64_t all[6] = {(uint64_t)(uintptr_t)g_in, (uint64_t)(uintptr_t)g_out, (uint64_t)(uintptr_t)g_vin, (uint64_t)(uintptr_t)g_vout, g_code, (uint64_t)(uintptr_t)g_returned};
    register const uint64_t *of __asm__("x0") = all;
    __asm__ volatile(
        "stp x29, x30, [sp, #-16]!\n"
        "ldp x19, x20, [%0]\n ldp x21, x24, [%0, #16]\n ldp x25, x26, [%0, #32]\n"
        "ld1 {v0.2d, v1.2d, v2.2d, v3.2d}, [x21], #64\n ld1 {v4.2d, v5.2d, v6.2d, v7.2d}, [x21], #64\n"
        "ld1 {v8.2d, v9.2d, v10.2d, v11.2d}, [x21], #64\n ld1 {v12.2d, v13.2d, v14.2d, v15.2d}, [x21], #64\n"
        "ld1 {v16.2d, v17.2d, v18.2d, v19.2d}, [x21], #64\n ld1 {v20.2d, v21.2d, v22.2d, v23.2d}, [x21], #64\n"
        "ld1 {v24.2d, v25.2d, v26.2d, v27.2d}, [x21], #64\n ld1 {v28.2d, v29.2d, v30.2d, v31.2d}, [x21], #64\n"
        "ldp x0, x1, [x19]\n ldp x2, x3, [x19, #16]\n ldp x4, x5, [x19, #32]\n ldp x6, x7, [x19, #48]\n"
        "ldp x8, x9, [x19, #64]\n ldp x10, x11, [x19, #80]\n ldp x12, x13, [x19, #96]\n ldp x14, x15, [x19, #112]\n"
        "blr x25\n"
        "stp x16, x17, [x26]\n"
        "stp x0, x1, [x20]\n stp x2, x3, [x20, #16]\n stp x4, x5, [x20, #32]\n stp x6, x7, [x20, #48]\n"
        "stp x8, x9, [x20, #64]\n stp x10, x11, [x20, #80]\n stp x12, x13, [x20, #96]\n stp x14, x15, [x20, #112]\n"
        "st1 {v0.2d, v1.2d, v2.2d, v3.2d}, [x24], #64\n st1 {v4.2d, v5.2d, v6.2d, v7.2d}, [x24], #64\n"
        "st1 {v8.2d, v9.2d, v10.2d, v11.2d}, [x24], #64\n st1 {v12.2d, v13.2d, v14.2d, v15.2d}, [x24], #64\n"
        "st1 {v16.2d, v17.2d, v18.2d, v19.2d}, [x24], #64\n st1 {v20.2d, v21.2d, v22.2d, v23.2d}, [x24], #64\n"
        "st1 {v24.2d, v25.2d, v26.2d, v27.2d}, [x24], #64\n st1 {v28.2d, v29.2d, v30.2d, v31.2d}, [x24], #64\n"
        "ldp x29, x30, [sp], #16\n"
        : "+r"(of)
        : : "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x19", "x20", "x21",
          "x22", "x23", "x24", "x25", "x26", "x27", "x28", "x30", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12",
          "v13", "v14", "v15", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31", "cc", "memory");
}
static void ready(uint32_t at, const void *rdi) {
    for (int i = 0; i < 16; i++) g_in[i] = 0x1111111111111111u * (unsigned)i;
    for (int i = 0; i < 32; i++) g_vin[i][0] = i + 0.5, g_vin[i][1] = -i;
    g_in[4] = (uint64_t)(uintptr_t)(g_stack + 0x380), g_in[7] = (uint64_t)(uintptr_t)rdi, g_stack[0x380] = 0x5678;
    g_code = (uint64_t)(uintptr_t)g_place.exec + at;
}
static Job g_job[8], g_lamps;
static Map g_map[4];
static Sun g_sun;
static void adds(void) {
    ready(AT_ADDS, &g_sun), call();
    assert(!memcmp(g_vin, g_vout, sizeof g_vin) && g_out[0] == 0x99);
    for (int i = 1; i < 16; i++) assert(g_out[i] == g_in[i] + (i == 4 ? 8 : 0));
}
// What a job does: 0: nothing, as its part isn't among them; -1: the lamps; else the number of parts.
static int records(const Job *j) {
    ready(AT_RECORDS, j), call();
    assert(!memcmp(g_vin, g_vout, sizeof g_vin));
    assert(g_out[4] == g_in[4] + 8 && g_out[3] == g_in[3] && g_out[5] == g_in[5] && g_out[7] == g_in[7]);
    for (int i = 12; i < 16; i++) assert(g_out[i] == g_in[i]);
    assert(g_out[10] == g_in[10] && g_out[11] == g_in[11] && g_out[6] == (g_out[0] == 1 ? g_in[7] + 0x30 : g_in[6]));
    assert(g_returned[0] == 0x5678 && !(uint32_t)g_returned[1]); // the caller looks at both
    return g_out[0] == 1 ? (int)g_out[2] : g_out[0] == 2 ? 0 : -1;
}
static void is(const int *which, const int *map, const int *part) {
    for (int i = 0; i < 8; i++) assert(g_sun.job[i] == &g_job[which[i]] && g_sun.job[i]->map == map[i] && g_sun.job[i]->part == part[i]);
}
// The shares as 1423b11f0 works them out: part 0 also gets what is left over. Every draw has to be in one of them.
static int shares(uint32_t draws) {
    static uint8_t seen[5000];
    memset(seen, 0, sizeof seen), g_map[1].n = draws;
    int all = 0, jobs = 0;
    for (int i = 0; i < 8 && g_sun.job[i]->map < g_sun.maps; i++) { // those that the game adds
        const Job *j = g_sun.job[i];
        const int parts = records(j);
        if (j->map != 1 || !parts) continue;
        assert(!all || parts == all), all = parts, jobs++;
        const int share = (int)draws / parts, rest = (int)draws - parts * share;
        const int from = j->part ? (j->part - parts) * share + (int)draws : 0, n = j->part ? share : share + rest;
        for (int k = from; k < from + n; k++) seen[k]++;
    }
    for (uint32_t k = 0; k < draws; k++) assert(seen[k] == 1);
    assert(jobs == all);
    return jobs;
}

int main(void) {
    static uint8_t meta[HEADER + 3 * sizeof(Fn)];
    const Fn f[3] = {{0x140001000, 0, 0}, {RECORDS, AT_RECORDS, 0}, {ADDS, AT_ADDS, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    assert(!os_code_alloc(&g_place, SIZE));
    uint8_t *const code = g_place.rw;
    const uint32_t none = 0xd503201f; // nop
    for (int i = 0; i < SIZE; i += 4) memcpy(code + i, &none, 4);
    const uint64_t runs = (uint64_t)(uintptr_t)g_place.exec;
#define END(size) 0x91000084 | (size) << 10 /* add x4, x4, #size */, 0xa8c13083 /* ldp x3, x12, [x4], #16 */, 0xa8c1388d /* ldp x13, x14, [x4], #16 */, \
                  0xa8c1148f /* ldp x15, x5, [x4], #16 */, 0xf8408490 /* ldr x16, [x4], #8 */, 0x52800011 /* mov w17, #0 */, 0xa8c17bfd /* ldp x29, x30, [sp], #16 */, 0xd65f03c0 /* ret */
    const uint32_t added[] = {0xd2801320 /* mov x0, #0x99 */, END(0x468)};
    const uint32_t did[] = {0xaa0503e2 /* mov x2, x5 */, 0xaa0f03e6 /* mov x6, x15 */, 0xd2800020 /* mov x0, #1 */, END(0xa8)};
    const uint32_t nothing[] = {0xd2800040 /* mov x0, #2 */, 0x14000008 /* b to 0x254 */}, lamps[] = {0xd2800060 /* mov x0, #3 */, END(0xa8)};
    memcpy(code + AT_ADDS, adds_start, sizeof adds_start), memcpy(code + AT_ADDS + sizeof adds_start, added, sizeof added);
    uint8_t *const r = code + AT_RECORDS;
    memcpy(r, records_start, sizeof records_start), memcpy(r + COUNTED, counted, sizeof counted), memcpy(r + COUNTED + 16, did, sizeof did);
    memcpy(r + 0x230, nothing, sizeof nothing), memcpy(r + 0x250, lamps, sizeof lamps);
    const uint64_t table = (uint64_t)(uintptr_t)g_table;
    memcpy(r + 0x8e8, &table, 8);

    static uint8_t before[SIZE];
    memcpy(before, code, SIZE);
#define REFUSES(n, size) (assert(!bg3_shadow_parts_code(meta, n, code, size, runs)), assert(!memcmp(before, code, SIZE)))
    REFUSES(3, SIZE); // nobody asked for it
    setenv("BG3_SHADOW_PARTS", "0", 1), REFUSES(3, SIZE);
    setenv("BG3_SHADOW_PARTS", "6", 1), REFUSES(3, SIZE);
    setenv("BG3_SHADOW_PARTS", "5", 1), setenv("BG3_FAR_SHADOW", "2", 1), REFUSES(3, SIZE);
    setenv("BG3_FAR_SHADOW", "1", 1), REFUSES(2, SIZE), REFUSES(3, AT_RECORDS + COUNTED); // a function is missing
    const struct { uint32_t at, n; } needs[3] = {{AT_ADDS, 5}, {AT_RECORDS, 17}, {AT_RECORDS + COUNTED, 4}};
    for (int k = 0; k < 3; k++) for (uint32_t i = 0; i < needs[k].n; i++) { // or something else is there
        uint8_t *at = code + needs[k].at + 4 * i;
        memcpy(at, &none, 4), assert(!bg3_shadow_parts_code(meta, 3, code, SIZE, runs));
        memcpy(at, before + (at - code), 4), assert(!memcmp(before, code, SIZE));
    }
    assert(bg3_shadow_parts_code(meta, 3, code, SIZE, runs));
    assert(!os_code_seal(&g_place));

    // The game's list, with four maps, and with two.
    static uint64_t buffer[8];
    const int same[8] = {0, 1, 2, 3, 4, 5, 6, 7}, map[8] = {0, 1, 2, 3, 3, 3, 3, 3}, part[8] = {0, 0, 0, 0, 1, 2, 3, 4};
    const int which[8] = {0, 1, 4, 5, 6, 7, 2, 3}, map2[8] = {0, 1, 1, 1, 1, 1, 2, 3}, part2[8] = {0, 0, 1, 2, 3, 4, 0, 0};
    for (int m = 0; m < 4; m++) g_sun.map[m] = &g_map[m], g_map[m].n = 700;
    for (int i = 0; i < 8; i++) g_sun.job[i] = &g_job[i], g_job[i] = (Job){.kind = JOB, .of = &g_sun, .map = map[i], .part = part[i], .buffer = part[i] ? (uint64_t)(uintptr_t)&buffer[i] : 0};
    g_lamps = (Job){.kind = JOB, .of = &g_sun, .map = 1, .lamps = 1};
    const Sun as_made = g_sun;
    g_sun.maps = 4, adds(), is(same, map, part);
    assert(records(&g_job[0]) == 1 && records(&g_job[1]) == 1 && records(&g_job[2]) == 1 && records(&g_job[3]) == 5 && records(&g_job[7]) == 5); // the table, untouched
    g_sun.maps = 3, adds(), is(same, map, part);
    g_sun.maps = 2, adds(), is(which, map2, part2);
    adds(), is(which, map2, part2);
    assert(records(&g_job[0]) == 1 && records(&g_lamps) == -1);
    assert(shares(0) == 1 && shares(1) == 1 && shares(99) == 1 && shares(199) == 1 && shares(200) == 2 && shares(299) == 2 && shares(401) == 4 && shares(500) == 5 && shares(4999) == 5);
    // In turns, and with more maps again: always the game's list, bit for bit.
    g_ab_off = 1, bg3_shadow_parts_frame(), adds(), is(same, map, part), assert(shares(1000) == 1);
    g_ab_off = 0, bg3_shadow_parts_frame(), adds(), is(which, map2, part2), assert(shares(1000) == 5);
    g_sun.maps = 4, adds(), is(same, map, part), assert(!memcmp(&g_sun, &as_made, __builtin_offsetof(Sun, maps)));
    // Something else than expected stays as it is.
    g_sun.maps = 2;
    g_job[5].part = 7, adds(), assert(g_sun.job[2] == &g_job[2]), g_job[5].part = 2;
    g_job[5].kind++, adds(), assert(g_sun.job[2] == &g_job[2]), g_job[5].kind--;
    g_job[5].buffer = 0, adds(), assert(g_sun.job[2] == &g_job[2]), g_job[5].buffer = (uint64_t)(uintptr_t)&buffer[5];
    g_sun.job[7] = NULL, adds(), assert(g_sun.job[2] == &g_job[2]), g_sun.job[7] = &g_job[7];
    adds(), is(which, map2, part2);
    bg3_parts_order(NULL);
    assert(g_did[0][0].n && g_did[1][4].n && g_did[MAPS - 1][0].n == 1);
    puts("ok");
}
