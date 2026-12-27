// What a thread waits for. First the unwinder, with a table written by hand for three small functions, then the times: a thread
// waits for a semaphore, sleeps and yields for known times, and the lines have to say so.
#include "../runtime/include/bg3_cpu.h"
#include "../platform/os/os.h"
#include "../platform/os/sync.h"
#include "../platform/os/waits.h"
#include "../runtime/src/unwind.c"
#include "../runtime/src/waits.c"
#include <assert.h>
#include <pthread.h>
#include <unistd.h>

uint64_t g_bg3_moved;
volatile uint64_t bg3_world_frames, bg3_played_from;
static __thread const char *t_name = "?";
const char *bg3_thread_name(void) { return t_name; }
static Bg3ThreadState g_ts;
Bg3ThreadState *bg3_current_thread(void) { return &g_ts; }

// ---- An image: program header at 0, index at 0x100, tables at 0x200, code at 0x1000
static _Alignas(4096) uint8_t g_mem[0x4000];
static Bg3ElfImage g_image;
int bg3_elf_get_image_count(void) { return 1; }
const Bg3ElfImage *bg3_elf_get_image(int i) { return i ? NULL : &g_image; }
static uint8_t *g_at;
static void b(int n, const uint8_t *v) { memcpy(g_at, v, (size_t)n), g_at += n; }
#define B(...) b(sizeof((uint8_t[]){__VA_ARGS__}), (uint8_t[]){__VA_ARGS__})
static void w(int32_t v) { memcpy(g_at, &v, 4), g_at += 4; }
static uint8_t *function(uint8_t *cie, uint32_t at, uint32_t size, int n, const uint8_t *code) {
    uint8_t *fde = g_at;
    w(0), w((int32_t)(g_at - cie)), w((int32_t)(g_mem + at - g_at)), w((int32_t)size), B(0);
    b(n, code);
    while ((g_at - fde) % 4) B(0);
    const int32_t len = (int32_t)(g_at - fde - 4);
    memcpy(fde, &len, 4);
    return fde;
}
#define FN(at, size, ...) function(cie, at, size, sizeof((uint8_t[]){__VA_ARGS__}), (uint8_t[]){__VA_ARGS__})
static void make_image(void) {
    const uint64_t hdr = 0x100;
    const uint32_t type = HDR;
    memcpy(g_mem, &type, 4), memcpy(g_mem + 16, &hdr, 8);
    g_image = (Bg3ElfImage){.base = (uint64_t)(uintptr_t)g_mem, .map_size = sizeof g_mem, .phdr_va = (uint64_t)(uintptr_t)g_mem, .phnum = 1, .phentsize = 56};
    uint8_t *cie = g_at = g_mem + 0x200;
    w(0x14), w(0), B(1, 'z', 'R', 0, 1, 0x78, 16, 1, 0x1b, 0x0c, 7, 8, 0x90, 1, 0, 0); // sp + 8, the return address below it
    uint8_t *f[3];
    // push rbx; sub rsp, 0x20
    f[0] = FN(0x1000, 0x100, 0x41, 0x0e, 16, 0x83, 2, 0x44, 0x0e, 48);
    // push rbp; mov rbp, rsp; push r12: found by rbp. Then the end of the function in its middle, which is remembered around.
    f[1] = FN(0x1100, 0x100, 0x41, 0x0e, 16, 0x86, 2, 0x43, 0x0d, 6, 0x42, 0x8c, 3, 0x02, 0x40, 0x0a, 0x0c, 7, 8, 0x41, 0x0b);
    // sub rsp, 0x418: a longer number
    f[2] = FN(0x1200, 0x100, 0x47, 0x0e, 0xa0, 0x08);
    g_at = g_mem + 0x100;
    B(1, 0x1b, 3, 0x3b), w(0), w(3);
    for (int i = 0; i < 3; i++) w((int32_t)(0x1000 + 0x100 * i - 0x100)), w((int32_t)(f[i] - g_mem - 0x100));
}
static uint64_t g_stack[1024];
#define AT(x) ((uint64_t)(uintptr_t)(g_mem + (x)))
static uint64_t *g_sp; // as at the call to the port: the innermost return address
static void make_stack(void) { // the thread's start called 1200, that 1100, that 1000, and that waits
    uint64_t *s = g_stack + 1000;
    *--s = BG3_RET_SENTINEL;
    s -= 0x418 / 8;
    *--s = AT(0x1250);
    *--s = 0xbbbb; // rbp of 1200
    uint64_t *rbp = s;
    *--s = 0xcccc; // r12
    s -= 5;        // more than the table says: only rbp knows
    *--s = AT(0x11c0);
    *--s = 0x3333; // rbx
    s -= 4;
    *--s = AT(0x1040);
    g_sp = s;
    g_ts.stack_mem = (uint8_t *)g_stack - 4096, g_ts.stack_size = sizeof g_stack + 4096;
    g_ts.cpu.r[R_RSP] = (uint64_t)(uintptr_t)s, g_ts.cpu.r[R_RBP] = (uint64_t)(uintptr_t)rbp, g_ts.cpu.r[R_RBX] = 1, g_ts.cpu.r[R_R12] = 2;
}
static void test_unwind(void) {
    Unwind u = {.pc = AT(0x1040), .sp = (uint64_t)(uintptr_t)(g_sp + 1), .low = (uint64_t)(uintptr_t)g_stack, .high = (uint64_t)(uintptr_t)(g_stack + 1024)};
    u.kept[UNWIND_RBP] = g_ts.cpu.r[R_RBP], u.kept[UNWIND_RBX] = 1, u.kept[UNWIND_R12] = 2;
    assert(bg3_unwind(&u) && u.pc == AT(0x11c0) && u.kept[UNWIND_RBX] == 0x3333 && u.kept[UNWIND_R12] == 2);
    assert(bg3_unwind(&u) && u.pc == AT(0x1250) && u.kept[UNWIND_RBP] == 0xbbbb && u.kept[UNWIND_R12] == 0xcccc);
    const Unwind before = u;
    assert(bg3_unwind(&u) && u.pc == BG3_RET_SENTINEL);
    assert(!bg3_unwind(&u)); // nothing calls the start
    u = before, u.high = u.sp + 0x20;
    const uint64_t pc = u.pc;
    assert(!bg3_unwind(&u) && u.pc == pc); // beyond the stack
    u = before, u.pc = AT(0x1000 + 0x300 + 8);
    assert(!bg3_unwind(&u)); // no function there
    u = before, u.pc = AT(0x1003); // before `sub rsp`: only rbx has been pushed
    g_stack[0] = 0x77, g_stack[1] = 0x88;
    u.sp = u.low = (uint64_t)(uintptr_t)g_stack;
    assert(bg3_unwind(&u) && u.pc == 0x88 && u.kept[UNWIND_RBX] == 0x77);
}
// ---- Times
static GuestSem g_sem;
static uint64_t g_posted;
static int g_rounds; // how often the waiting one has gone on
static void *poster(void *unused) {
    (void)unused;
    t_name = "poster";
    for (int i = 0; i < 30; i++) {
        while (!__atomic_load_n(&g_sem.waiters, __ATOMIC_ACQUIRE)) usleep(100);
        usleep(4000);
        gs_post(&g_sem), g_posted++;
        while (__atomic_load_n(&g_rounds, __ATOMIC_ACQUIRE) <= i) usleep(100); // not `waiters`: it may wait again before this looks
    }
    return NULL;
}
static uint64_t native_stub(void (*fn)(void)) { // calls it with the registers where the stub leaves them
    const uint64_t *r = g_ts.cpu.r;
    uint64_t frame[10] = {0, 0, r[R_RBX], r[R_RSP], r[R_RBP], r[R_R12], 0, 0, 0, 0};
    register uint64_t x9 __asm__("x9") = (uint64_t)(uintptr_t)fn, x10 __asm__("x10") = (uint64_t)(uintptr_t)frame;
    __asm__ volatile("sub sp, sp, #80\n ldp x11, x12, [x10]\n stp x11, x12, [sp]\n ldp x11, x12, [x10, #16]\n stp x11, x12, [sp, #16]\n"
                     "ldp x11, x12, [x10, #32]\n stp x11, x12, [sp, #32]\n ldp x11, x12, [x10, #48]\n stp x11, x12, [sp, #48]\n str xzr, [sp, #64]\n"
                     "blr x9\n add sp, sp, #80\n" : "+r"(x9), "+r"(x10) : : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x30", "cc", "memory",
                     "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31");
    return 0;
}
static __attribute__((noinline)) void wait_for_it(void) { WAITS_FROM("semaphore"); gs_wait(&g_sem, NULL); }
static void compute(uint64_t ns) { for (const uint64_t t = os_thread_cpu_ns(); os_thread_cpu_ns() - t < ns;) {} }
int main(void) {
    make_image(), make_stack(), test_unwind();
    bg3_waits_start();
    assert(!os_waits); // nobody asked
    setenv("BG3_WAITS", "me", 1);
    bg3_waits_start();
    assert(os_waits);
    char path[] = "/tmp/waits_test.XXXXXX";
    const int fd = mkstemp(path), out = dup(2);
    pthread_t t;
    waits_sleep(1000); // another thread's: isn't counted
    assert(!g_stacks);
    t_name = "me";
    bg3_played_from = 1;
    waits_sleep(1000); // from here on
    assert(g_begin && !g_stacks);
    // A driver's call: what waits inside it isn't counted again, and its own computing isn't waiting.
    const uint64_t called = os_monotonic_ns();
    WAITS_BEGIN("driver", &g_ts.cpu);
    waits_sleep(3000000), compute(2000000), errno = 5;
    WAITS_END();
    assert(errno == 5 && g_stacks == 1 && g_waited >= 3000000 && g_waited <= os_monotonic_ns() - called - 2000000);
    // A wait that belongs to no call of the game: the last one is over, another return address lies in its place.
    WAITS_FROM_CPU("sleep", &g_ts.cpu);
    const uint64_t back = *g_sp;
    *g_sp = AT(0x1050), waits_sleep(1000), *g_sp = back;
    int found = 0;
    for (int i = 0; i < GROUPS; i++) found += g_groups[i].n && !strcmp(g_groups[i].kind, "elsewhere in the port") && !g_groups[i].chain[0];
    assert(found == 1);
    begin_again(os_monotonic_ns());
    pthread_create(&t, NULL, poster, NULL);
    double sleeps = 0, spins = 0;
    for (int i = 0; i < 30; i++) {
        native_stub(wait_for_it);
        __atomic_fetch_add(&g_rounds, 1, __ATOMIC_RELEASE);
        compute(2000000);
        WAITS_FROM_CPU("sleep", &g_ts.cpu);
        uint64_t t0 = os_monotonic_ns();
        waits_sleep(1000000), sleeps += (double)(os_monotonic_ns() - t0);
        WAITS_FROM_CPU("yields", &g_ts.cpu);
        t0 = os_monotonic_ns();
        for (uint32_t row = 0; row < 40; row++) { const uint64_t now = os_monotonic_ns(); compute(20000), os_waits->spun(row, now); }
        spins += (double)(os_monotonic_ns() - t0);
        uint64_t kept[8]; // later calls write over the stack before the row of yields is known to be over
        memcpy(kept, g_sp, sizeof kept), memset(g_sp, 0x55, sizeof kept);
        WAITS_FROM_CPU("clock", &g_ts.cpu);
        os_waits->spun(0, os_monotonic_ns()), end_spin();
        memcpy(g_sp, kept, sizeof kept);
        bg3_world_frames += 10;
    }
    pthread_join(t, NULL);
    end_spin();
    // Before the report: the groups
    const Group *sem = NULL, *sleep = NULL, *yields = NULL, *other = NULL;
    for (int i = 0; i < GROUPS; i++) if (g_groups[i].n) *(!strcmp(g_groups[i].kind, "semaphore") ? &sem : !strcmp(g_groups[i].kind, "sleep") ? &sleep : !strcmp(g_groups[i].kind, "yields") ? &yields : &other) = &g_groups[i];
    assert(sem && sleep && yields && other && other->n == 30);
    for (const Group *const *g = (const Group *const[]){sem, sleep, yields, NULL}; *g; g++)
        assert((*g)->chain[0] == AT(0x1040) && (*g)->chain[1] == AT(0x11c0) && (*g)->chain[2] == AT(0x1250) && !(*g)->chain[3]);
    assert(g_whole == g_stacks - 30);
    assert(sem->n >= 30 && sem->ns > 30 * 3500000ull && sem->late < sem->ns / 2);
    assert(!strcmp(sem->by[0], "poster") && sem->woke[0] >= 25);
    assert(sleep->n == 30 && (double)sleep->ns > sleeps * 0.9 && (double)sleep->ns <= sleeps);
    assert(yields->n == 30 && (double)yields->ns > spins * 0.9 && (double)yields->ns <= spins * 1.01);
    dup2(fd, 2);
    waits_sleep(1000); // and now it's 300 frames
    dup2(out, 2);
    assert(!g_groups[0].n && g_frames == 300);
    char text[4000] = "";
    double frames, wall, cpu, waited, yielded, late, neither;
    assert(pread(fd, text, sizeof text - 1, 0) > 0);
    fputs(text, stderr);
    assert(sscanf(text, "[waits] %lf frames, %lf ms each: me computed %lf, waited %lf (yields %lf of it; after it had been woken %lf), neither %lf", &frames, &wall, &cpu, &waited, &yielded, &late, &neither) == 7);
    assert(frames == 300 && wall > cpu && cpu > 0.18 && neither > -0.05 && neither < wall / 2);
    assert(strstr(text, "ms, 0.10 times") && strstr(text, "woken by poster"));
    // One of the game's systems instead of a thread: what is waited for in it, on whichever thread it runs.
    setenv("BG3_WAITS", "in:142205930", 1), bg3_waits_start();
    assert(g_system == 0x142205930);
    begin_again(os_monotonic_ns());
    waits_sleep(1000), os_waits->system(0x142205931, 1), waits_sleep(1000);
    assert(!g_stacks); // not in it, though this thread was the measured one
    t_name = "another", os_waits->system(0x142205930, 1), waits_sleep(1000);
    assert(g_stacks == 1);
    os_waits->system(0x142205931, 0), waits_sleep(1000);
    assert(g_stacks == 2); // the end of one within it
    os_waits->system(0x142205930, 0), waits_sleep(1000);
    assert(g_stacks == 2);
    unlink(path);
    puts("ok");
}
