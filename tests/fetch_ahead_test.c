// The hooks in the loops over kinds of entities: stand-ins with the same instructions, once with and once without fetching ahead.
#include "../platform/os/os.h"
#include "../runtime/src/fetch_ahead.c"
#include <assert.h>
#include <sys/mman.h>
#include <unistd.h>

static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "fetch") && g_off; }
enum { KINDS = 40 };
static uint8_t g_kind[KINDS][0x400] __attribute__((aligned(64)));
static uint64_t g_table[2] = {0x1234567890}; // what it points to isn't there; asking for it does no harm
static uint64_t g_at[LOOPS];
typedef struct { uint64_t info, entities, place, x28, kept; } Out;

// One step: at place i of a list with n kinds. All registers that aren't the loop's own have to stay as they are.
static Out step(int k, const uint8_t *list, uint64_t i, uint64_t n) {
    uint64_t io[8] = {g_at[k], (uint64_t)(uintptr_t)list, i, n};
    __asm__ volatile("mov x20, %0\n ldp x16, x12, [x20]\n mov x14, x12\n ldp x5, x1, [x20, #16]\n mov x15, x5\n mov x21, sp\n"
                     "mov x0, #100\n mov x3, #103\n mov x4, #104\n mov x6, #106\n mov x7, #107\n mov x9, #109\n mov x10, #110\n mov x11, #111\n mov x13, #113\n"
                     "cbnz %1, 1f\n mov x8, #108\n b 2f\n1: mov x2, #102\n2: blr x16\n"
                     "cmp %1, #1\n b.eq 3f\n b.gt 4f\n stp x2, x22, [x20]\n str x5, [x20, #16]\n sub x8, x8, #108\n b 5f\n"
                     "3: stp x8, x22, [x20]\n str x5, [x20, #16]\n sub x8, x2, #102\n b 5f\n4: stp x1, x22, [x20]\n str x15, [x20, #16]\n sub x8, x2, #102\n5: str x28, [x20, #24]\n"
                     "sub x0, x0, #100\n sub x3, x3, #103\n sub x4, x4, #104\n sub x6, x6, #106\n sub x7, x7, #107\n sub x9, x9, #109\n sub x10, x10, #110\n sub x11, x11, #111\n sub x13, x13, #113\n"
                     "orr x0, x0, x3\n orr x0, x0, x4\n orr x0, x0, x6\n orr x0, x0, x7\n orr x0, x0, x8\n orr x0, x0, x9\n orr x0, x0, x10\n orr x0, x0, x11\n orr x0, x0, x13\n mov x3, sp\n sub x3, x3, x21\n orr x0, x0, x3\n str x0, [x20, #32]\n"
                     :: "r"(io), "r"((uint64_t)k) : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x20", "x21", "x22",
                     "x23", "x28", "x30", "cc", "memory");
    return (Out){io[0], io[1], io[2], io[3], io[4]};
}
int main(void) {
    static uint8_t meta[HEADER + (LOOPS + 1) * sizeof(Fn)];
    enum { SIZE = 0x4000, STEP = 0x400 };
    Fn f[LOOPS + 1] = {{0x140001000, 0, 0}};
    for (int k = 0; k < LOOPS; k++) f[k + 1] = (Fn){place[k].fn, (uint32_t)(STEP * (k + 1)), 0};
    memcpy(meta + HEADER, f, sizeof f);
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    uint8_t *w = code.rw;
    const uint64_t at = (uint64_t)(uintptr_t)code.exec;
    memset(w, 0, SIZE);
    assert(!bg3_fetch_ahead_code(meta, LOOPS + 1, w, SIZE, at)); // nobody asked for it
    setenv("BG3_FETCH_AHEAD", "2", 1);
    assert(!bg3_fetch_ahead_code(meta, LOOPS + 1, w, SIZE, at)); // something else is there
    for (int k = 0; k < LOOPS; k++) {
        const uint32_t ret = 0xd65f03c0;
        uint8_t *p = w + STEP * (k + 1) + place[k].at;
        memcpy(p - 8, place[k].is, sizeof place[k].is), memcpy(p + 16, &ret, 4);
        g_at[k] = at + STEP * (uint64_t)(k + 1) + place[k].at;
    }
    assert(!bg3_fetch_ahead_code(meta, LOOPS, w, SIZE, at) && !memcmp(w + STEP + place[0].at - 8, place[0].is, 24)); // one isn't there
    assert(bg3_fetch_ahead_code(meta, LOOPS + 1, w, SIZE, at) && memcmp(w + STEP + place[0].at, place[0].is + 2, 16));
    assert(!os_code_seal(&code));

    // The list ends where the memory ends: whoever reads behind it doesn't come back.
    const size_t page = (size_t)sysconf(_SC_PAGESIZE);
    uint8_t *two = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    assert(two != MAP_FAILED && !mprotect(two + page, page, PROT_NONE));
    uint32_t lists = 0, kinds = 0, looked = 0, none = 0;
    for (int on = 0; on < 2; on++) {
        g_off = !on, bg3_fetch_ahead_frame();
        for (int k = 0; k < LOOPS; k++)
            for (uint64_t n = 1; n <= KINDS; n++) {
                uint8_t *list = two + page - n * 64;
                for (uint64_t i = 0; i < n; i++) {
                    const uint64_t p = (uint64_t)(uintptr_t)g_kind[i], table = i % 3 ? (uint64_t)(uintptr_t)g_table : i % 2 ? 0 : 0x1234567890; // without entities there may be no tables
                    memcpy(list + i * 64 + 0x30, &p, 8), memcpy(g_kind[i] + 0x138, &table, 8), memcpy(g_kind[i] + 0x148, &table, 8), *(uint32_t *)(g_kind[i] + 0x1ec) = i % 3 ? (uint32_t)i : 0;
                }
                for (uint64_t i = 0; i < n; i++) {
                    const Out o = step(k, list, i, n);
                    assert(o.info == (uint64_t)(uintptr_t)g_kind[i] && o.entities == (i % 3 ? i : 0) && o.place == i * 64 && o.x28 == (uint64_t)(uintptr_t)list + i * 64 && !o.kept);
                    if (on) lists += !i, kinds += i ? 0 : (uint32_t)n, looked++, none += i % 3 == 0;
                }
            }
    }
    assert(lists == bg3_fetch_did[0] && kinds == bg3_fetch_did[1] && looked == bg3_fetch_did[2] && none == bg3_fetch_did[3]);
    for (int i = 2; i < 300; i++) bg3_fetch_ahead_frame();
    assert(!bg3_fetch_did[0] && !bg3_fetch_did[3]);
    puts("ok");
    return 0;
}
