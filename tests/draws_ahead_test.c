// The hooks in the two loops over the list of draws: stand-ins with the same instructions, with and without fetching ahead.
#include "../platform/os/os.h"
#include "../runtime/src/draws_ahead.c"
#include <assert.h>
#include <sys/mman.h>
#include <unistd.h>

static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "draws") && g_off; }
enum { DRAWS_MOST = 40, ENTRY = 48, WRONG = 0x1230 }; // WRONG: nothing is there; asking for it does no harm, reading it does
static uint8_t g_thing[DRAWS_MOST][0x100] __attribute__((aligned(64)));
static uint64_t g_at[LOOPS];
typedef struct { uint64_t list, entry, key, same, kept; } Out;

// One step: at place i of a list with n entries, the key before was `before`. All registers that aren't the loop's own have to stay as they are.
static Out step(int k, const uint64_t *job, uint64_t i, uint64_t n, uint64_t before) {
    uint64_t io[6] = {g_at[k], (uint64_t)(uintptr_t)job, i * ENTRY, n * ENTRY, before};
    __asm__ volatile("mov x20, %0\n mov x21, sp\n ldp x16, x14, [x20]\n ldp x13, x5, [x20, #16]\n ldr x0, [x20, #32]\n mov x24, x14\n mov x25, x13\n mov x26, x5\n mov x27, x0\n"
                     "mov x2, #102\n mov x4, #104\n mov x6, #106\n mov x7, #107\n mov x8, #108\n mov x9, #109\n mov x10, #110\n mov x11, #111\n mov x15, #115\n mov x23, #123\n"
                     "blr x16\n stp x12, x28, [x20]\n stp x3, x1, [x20, #16]\n"
                     "sub x2, x2, #102\n sub x4, x4, #104\n sub x6, x6, #106\n sub x7, x7, #107\n sub x8, x8, #108\n sub x9, x9, #109\n sub x10, x10, #110\n sub x11, x11, #111\n sub x15, x15, #115\n sub x23, x23, #123\n"
                     "sub x14, x14, x24\n sub x13, x13, x25\n sub x5, x5, x26\n sub x0, x0, x27\n mov x1, sp\n sub x1, x1, x21\n"
                     "orr x0, x0, x2\n orr x0, x0, x4\n orr x0, x0, x6\n orr x0, x0, x7\n orr x0, x0, x8\n orr x0, x0, x9\n orr x0, x0, x10\n orr x0, x0, x11\n orr x0, x0, x15\n orr x0, x0, x23\n"
                     "orr x0, x0, x14\n orr x0, x0, x13\n orr x0, x0, x5\n orr x0, x0, x1\n str x0, [x20, #32]\n"
                     :: "r"(io) : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x20", "x21", "x22", "x23", "x24", "x25",
                     "x26", "x27", "x28", "x30", "cc", "memory");
    return (Out){io[0], io[1], io[2], io[3], io[4]};
}
int main(void) {
    enum { SIZE = 0x4000, FN = 0x400 };
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{0x140001000, 0, 0}, {DRAWS, FN, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    uint8_t *w = code.rw;
    const uint64_t at = (uint64_t)(uintptr_t)code.exec;
    memset(w, 0, SIZE);
    assert(!bg3_draws_ahead_code(meta, 2, w, SIZE, at)); // nobody asked for it
    setenv("BG3_DRAWS_AHEAD", "1", 1);
    assert(!bg3_draws_ahead_code(meta, 2, w, SIZE, at)); // something else is there
    for (int k = 0; k < LOOPS; k++) memcpy(w + FN + place[k].at, place[k].is, sizeof place[k].is), g_at[k] = at + FN + place[k].at;
    assert(!bg3_draws_ahead_code(meta, 1, w, SIZE, at) && !memcmp(w + FN + place[0].at, place[0].is, sizeof place[0].is)); // the function isn't there
    w[FN + place[1].at] ^= 1;
    assert(!bg3_draws_ahead_code(meta, 2, w, SIZE, at) && !memcmp(w + FN + place[0].at, place[0].is, sizeof place[0].is)); // one of the two is another: neither is touched
    w[FN + place[1].at] ^= 1;
    assert(bg3_draws_ahead_code(meta, 2, w, SIZE, at) && memcmp(w + FN + place[0].at, place[0].is, 16));
    for (int k = 0; k < LOOPS; k++) {
        assert(!memcmp(w + FN + place[k].at + 16, place[k].is + 4, 8)); // what follows the hook is still there
        const uint32_t tell[2] = {0x9a9f17e1 /* cset x1, eq */, 0xd65f03c0 /* ret */};
        memcpy(w + FN + place[k].at + 16, tell, 8);
    }
    assert(!os_code_seal(&code));

    // The list ends where the memory ends: whoever reads behind it doesn't come back.
    const size_t page = (size_t)sysconf(_SC_PAGESIZE);
    uint8_t *two = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    assert(two != MAP_FAILED && !mprotect(two + page, page, PROT_NONE));
    for (int i = 0; i < DRAWS_MOST; i++) memcpy(g_thing[i] + 0x80, &(uint64_t){WRONG}, 8);
    uint32_t steps = 0;
    for (int on = 0; on < 2; on++) {
        g_off = !on, bg3_draws_ahead_frame();
        for (int k = 0; k < LOOPS; k++)
            for (uint64_t n = 1; n <= DRAWS_MOST; n++) {
                uint8_t *list = two + page - n * ENTRY;
                uint64_t job[16] = {0};
                job[k ? 15 : 1] = (uint64_t)(uintptr_t)list;
                for (uint64_t i = 0; i < n; i++) { // without fetching ahead no thing is read, with it neither the first nor the last
                    const uint64_t e[6] = {on && i && i + 1 < n ? (uint64_t)(uintptr_t)g_thing[i] : WRONG, WRONG, 0, 0, i / 3, 0};
                    memcpy(list + i * ENTRY, e, sizeof e);
                }
                for (uint64_t i = 0; i < n; i++) {
                    const uint64_t before = i ? (i - 1) / 3 : 0;
                    const Out o = step(k, job, i, n, before);
                    assert(o.list == (uint64_t)(uintptr_t)list && o.entry == o.list + i * ENTRY && o.key == i / 3 && o.same == (before == i / 3) && !o.kept);
                    steps++;
                }
            }
    }
    printf("%u steps\nok\n", steps);
    return 0;
}
