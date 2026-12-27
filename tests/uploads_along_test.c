// The mark that sends uploads along with the picture: set only where the system begins, cleared only where it ends.
#include "../platform/os/os.h"
#include "../runtime/src/uploads_along.c"
#include <assert.h>

static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "uploads") && g_off; }
enum { SIZE = 0x4000, B = 0x40, E = 0x1000 };
static uint8_t g_tls[0x25000] __attribute__((aligned(16))), g_record[0x50] __attribute__((aligned(16)));
static uint64_t g_stack[64] __attribute__((aligned(16))), g_at;
static void put(uint32_t at, const void *v, size_t n) { memcpy(g_tls + sizeof g_tls - at, v, n); }
static void begin(uint64_t back) {
    uint64_t *const top = g_stack + 40;
    memset(g_stack, 0x55, sizeof g_stack), *top = back;
    register uint64_t x4 __asm__("x4") = (uint64_t)(uintptr_t)top, x9 __asm__("x9") = g_at + B, x3 __asm__("x3") = 3, x0 __asm__("x0") = 1, x12 __asm__("x12") = 12;
    register uint64_t x14 __asm__("x14") = 14, x15 __asm__("x15") = 15, x21 __asm__("x21") = (uint64_t)(uintptr_t)(g_tls + sizeof g_tls);
    __asm__ volatile("blr x9" : "+r"(x4), "+r"(x9), "+r"(x3), "+r"(x0), "+r"(x12), "+r"(x14), "+r"(x15), "+r"(x21) :: "x16", "x17", "x22", "x23", "x30", "cc", "memory");
    assert(x4 == (uint64_t)(uintptr_t)(top - 5) && x3 == 3 && x0 == 1 && x12 == 12 && x14 == 14 && x15 == 15 && x9 == g_at + B);
    assert(top[0] == back && top[-1] == 15 && top[-2] == 14 && top[-3] == 12 && top[-4] == 3 && top[-5] == 1 && top[-6] == 0x5555555555555555 && top[1] == 0x5555555555555555);
}
static void end(uint64_t back) {
    uint64_t *const low = g_stack + 8;
    memset(g_stack, 0x55, sizeof g_stack), low[3] = 33, low[4] = 12, low[5] = 14, low[6] = 15, low[7] = back;
    register uint64_t x4 __asm__("x4") = (uint64_t)(uintptr_t)low, x9 __asm__("x9") = g_at + E + OUT_AT, x3 __asm__("x3") = (uint64_t)(uintptr_t)g_record, x0 __asm__("x0") = 0;
    register uint64_t x12 __asm__("x12") = 0, x14 __asm__("x14") = 0, x15 __asm__("x15") = 0;
    __asm__ volatile("blr x9\n mov x0, x16" : "+r"(x4), "+r"(x9), "+r"(x3), "+r"(x0), "+r"(x12), "+r"(x14), "+r"(x15) :: "x16", "x17", "x22", "x23", "x30", "cc", "memory");
    assert(x4 == (uint64_t)(uintptr_t)(low + 8) && x0 == back && x3 == 33 && x12 == 12 && x14 == 14 && x15 == 15);
}
int main(void) {
    static uint8_t meta[HEADER + 3 * sizeof(Fn)];
    const Fn f[3] = {{0x140001000, 0, 0}, {BEGIN, B, 0}, {END, E, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    uint8_t *const w = code.rw;
    g_at = (uint64_t)(uintptr_t)code.exec;
    const uint32_t nop = 0xd503201f, ret = 0xd65f03c0, back[2] = {0xa8c17bfd /* ldp x29, x30, [sp], #16 */, ret};
    for (int i = 0; i < SIZE / 4; i++) memcpy(w + i * 4, &nop, 4);
    memcpy(w + B, begin_is, 16), memcpy(w + B + 16, back, 8), memcpy(w + E + OUT_AT, out_is, 16), memcpy(w + E + OUT_AT + 16, &ret, 4);
    static uint8_t before[SIZE];
    memcpy(before, w, SIZE);
#define CODE(n, size) bg3_uploads_along_code(meta, n, code.rw, size, g_at)
    assert(!CODE(3, SIZE)); // nobody asked for it
    setenv("BG3_UPLOADS_ALONG", "0", 1), assert(!CODE(3, SIZE));
    setenv("BG3_UPLOADS_ALONG", "1", 1);
    w[B + 5] ^= 1, assert(!CODE(3, SIZE)), w[B + 5] ^= 1; // something else is there
    w[E + OUT_AT + 9] ^= 1, assert(!CODE(3, SIZE)), w[E + OUT_AT + 9] ^= 1;
    assert(!CODE(2, SIZE) && !CODE(3, E + OUT_AT + 12) && !memcmp(before, w, SIZE)); // one is missing, or cut off
    assert(CODE(3, SIZE) && !memcmp(w + B + 16, back, 8));
    assert(!os_code_seal(&code));

    const uint64_t system = 0x142206db7, done = 0x1422079a1, thrown = 0x14220ac3d, group = 0x14751b7bf, group_done = 0x14751bbc4;
    const uint64_t none = 0, record = (uint64_t)(uintptr_t)g_record;
    const uint8_t made = 1;
    begin(system);                                                           // the thread's object isn't made yet
    put(0x24ba8, &record, 8), begin(system), assert(!g_record[1]);           // what is there means nothing before that
    put(0x24ba0, &made, 1), put(0x24ba8, &none, 8), begin(system), assert(!bg3_uploads_begun); // made, but without a record
    put(0x24ba8, &record, 8);
    begin(group), assert(!g_record[1]);                                      // somebody else's
    begin(system), assert(!g_record[0] && g_record[1] == 2 && bg3_uploads_begun == 1);
    begin(group), end(group_done), assert(g_record[1] == 2 && !bg3_uploads_ended); // a group within
    end(done), assert(!g_record[1] && bg3_uploads_ended == 1);
    begin(system), end(thrown), assert(!g_record[1] && bg3_uploads_begun == 2 && bg3_uploads_ended == 2);
    end(done), assert(bg3_uploads_ended == 2);                               // nothing was set
    g_record[1] = 1, begin(system), end(done), assert(g_record[1] == 1);     // the thread that always works like that
    g_record[1] = 0, g_record[0] = 1, begin(system), assert(g_record[0] == 1 && !g_record[1]), g_record[0] = 0;
    for (size_t i = 2; i < sizeof g_record; i++) assert(!g_record[i]);
    begin(system), g_off = 1, bg3_uploads_along_frame(), end(done), assert(!g_record[1]); // switched off in between: still cleared
    begin(system), assert(!g_record[1]);
    g_off = 0, bg3_uploads_along_frame(), begin(system), assert(g_record[1] == 2), end(done);
    for (int i = 2; i < 600; i++) bg3_uploads_along_frame();
    assert(!bg3_uploads_begun && !bg3_uploads_ended);
    puts("ok");
}
