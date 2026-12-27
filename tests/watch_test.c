// The Mac's tool that watches memory: that every kind of load and store does the same through its second address as by itself, and that it
// finds what one side reads or writes and the other changes, down to 8 bytes.
#include "../platform/mac/watch.c"
void *lx_mmap(void *at, size_t len, int prot, int flags, int fd, int64_t off);
#include <assert.h>

uint64_t g_bg3_moved;
volatile uint64_t bg3_played_from = 1;
void (*bg3_overlap_watch)(int what, const void *of);
int bg3_view_readers(unsigned char *to[BG3_VIEW_READERS]) { (void)to; return 0; }
const char *bg3_thread_name(void) { return "test"; }
int bg3_elf_read_code(uint64_t va, uint8_t *out, size_t n) { return (void)va, (void)out, (void)n, 0; }
uint64_t w64_jit_lookup_host_pc(size_t pc, size_t *off) { return *off = 0, (uint64_t)pc; }
Bg3ThreadState *bg3_current_thread(void) { return NULL; }
const char *bg3_tramp_name(uint64_t target) { return (void)target, NULL; }
uint64_t bg3_turns_job(int *depth) { return *depth = 0, 0; }

typedef struct { uint64_t x[16], q[64]; } Regs;
#define VECTORS(op) op " q0, q1, [x19, #128]\n" op " q2, q3, [x19, #160]\n" op " q4, q5, [x19, #192]\n" op " q6, q7, [x19, #224]\n"
// Each: a function that fills x0 to x15 and v0 to v7 from its argument, does the instruction, and writes them back.
#define CASE(n, insn) ".globl _case" #n "\n.p2align 4\n_case" #n ":\n stp x19, x30, [sp, #-16]!\n mov x19, x0\n" VECTORS("ldp") \
    "ldp x0, x1, [x19]\n ldp x2, x3, [x19, #16]\n ldp x4, x5, [x19, #32]\n ldp x6, x7, [x19, #48]\n ldp x8, x9, [x19, #64]\n ldp x10, x11, [x19, #80]\n ldp x12, x13, [x19, #96]\n ldp x14, x15, [x19, #112]\n" \
    insn "\n stp x0, x1, [x19]\n stp x2, x3, [x19, #16]\n stp x4, x5, [x19, #32]\n stp x6, x7, [x19, #48]\n stp x8, x9, [x19, #64]\n stp x10, x11, [x19, #80]\n stp x12, x13, [x19, #96]\n stp x14, x15, [x19, #112]\n" \
    VECTORS("stp") "ldp x19, x30, [sp], #16\n ret\n"
// x0: the memory, x1: 24, a small offset; x2 = what is in the memory's first 8 bytes, x3 the next 8
#define ALL(C) C(0, "ldr x5, [x0]") C(1, "str x5, [x0, #8]") C(2, "ldrb w5, [x0, #3]") C(3, "ldrsh x5, [x0, #6]") C(4, "ldrsw x5, [x0], #12") C(5, "str w5, [x0, #-4]!") \
    C(6, "ldp x5, x6, [x0, #16]") C(7, "stp x5, x6, [x0], #32") C(8, "ldpsw x5, x6, [x0]") C(9, "ldp w5, w6, [x0, #8]!") C(10, "ldr x5, [x0, x1]") C(11, "str x5, [x0, w1, uxtw]") \
    C(12, "ldr q3, [x0]") C(13, "str q3, [x0, x1]") C(14, "ldp q2, q3, [x0, #32]") C(15, "stp d2, d3, [x0, #8]") C(16, "stp q2, q3, [x0, #-32]!") C(17, "ldr s3, [x0, #4]") C(18, "str b3, [x0], #1") \
    C(19, "ldar x5, [x0]") C(20, "stlr w5, [x0]") C(21, "ldaddal x5, x6, [x0]") C(22, "swpal x5, x6, [x0]") C(23, "casal x2, x6, [x0]") C(24, "casal x5, x6, [x0]") C(25, "caspal x2, x3, x6, x7, [x0]") \
    C(26, "ldsetb w5, w6, [x0]") C(27, "ld1 {v2.16b}, [x0]") C(28, "st1 {v2.4s, v3.4s}, [x0], #32") C(29, "ld1 {v2.d}[1], [x0]") C(30, "st1 {v2.s}[2], [x0], x1") C(31, "ld1r {v2.4s}, [x0]") \
    C(32, "ldr x0, [x0]") C(33, "str xzr, [x0]") C(34, "stp xzr, x5, [x0]") C(35, "ldur x5, [x0, #3]") C(36, "dc zva, x0") C(37, "ldnp q2, q3, [x0]") C(38, "ldapr x5, [x0]") C(39, "ldadd x5, xzr, [x0]") \
    C(40, "ldrsb w5, [x0, #7]") C(41, "ldr h3, [x0, x1, lsl #1]") C(42, "swpb w5, w5, [x0]") C(43, "ld2 {v2.4s, v3.4s}, [x0]") C(44, "ldr x5, [x0, x1, lsl #3]") C(45, "ldapur x5, [x0, #8]") \
    C(46, "ldaxr w5, [x0]\n stlxr w6, w7, [x0]") C(47, "ldxrb w5, [x0]\n stxrb w6, w7, [x0]") C(48, "ldaxr x5, [x0]\n stlxr w6, xzr, [x0]")
__asm__(".text\n.arch armv8.5-a\n" ALL(CASE));
#define NAMES_OF(n, insn) extern void case##n(Regs *);
#define TABLE(n, insn) {case##n, insn},
ALL(NAMES_OF)
static const struct { void (*run)(Regs *); const char *is; } g_cases[] = {ALL(TABLE)};
enum { CASES = sizeof g_cases / sizeof *g_cases };

static void handler(int sig, siginfo_t *si, void *context) { if (!watch_fault(si, context)) fprintf(stderr, "not ours: %p at %p\n", si->si_addr, (void *)__darwin_arm_thread_state64_get_pc(((ucontext_t *)context)->uc_mcontext->__ss)), _exit(sig); }
static uint8_t *g_mem;
static void phase(int what) { bg3_overlap_watch(what, NULL); }
static __attribute__((noinline)) uint64_t reads(const uint64_t *p) { return *(const volatile uint64_t *)p; }
static __attribute__((noinline)) void writes_(uint64_t *p) { *(volatile uint64_t *)p = 5; }

static uint32_t count(int last) { // volatile: the compiler doesn't know that a fault can change it
    uint32_t n = 0;
    for (uint32_t i = 0; i < PAIRS; i++) n += ((volatile Pair *)g_pairs)[i].n && ((g_pairs[i].kind & 7) >= LAST_READ) == last;
    return n;
}
static uint32_t pairs(void) { return count(0); }

int main(void) {
    setenv("BG3_WATCH_EVERY", "0", 1), setenv("BG3_PIECES", "1", 1);
    char folder[] = "/private/tmp/watch_testXXXXXX";
    assert(mkdtemp(folder)), setenv("BG3_WATCH", folder, 1);
    g_mem = lx_mmap(NULL, 32 << 20, 3, 0x22, -1, 0); // starts the pieces, and with them the watching
    assert(g_mem && pieces_owns(g_mem) && bg3_overlap_watch);
    struct sigaction sa = {.sa_sigaction = handler, .sa_flags = SA_SIGINFO};
    sigaction(SIGBUS, &sa, NULL), sigaction(SIGSEGV, &sa, NULL);

    // The same instructions on watched memory and on other memory.
    static uint8_t plain[UNIT] __attribute__((aligned(64)));
    g_range[0].close[0] = 1;
    int bad = 0;
    static uint64_t client;
    g_bg3_moved = (uint64_t)(uintptr_t)&client - 0x147b76950; // where the game keeps its level: there is none
    phase(OVERLAP_SIGNALS); // the first only sets the time
    phase(OVERLAP_SIGNALS);
    assert(g_phase == 1);
    for (int n = 0; n < CASES; n++) {
        Regs a, b;
        uint8_t *there = g_range[0].alias; // no faults that way
        for (int i = 0; i < 1024; i++) plain[i] = there[i] = (uint8_t)(i * 37 + n);
        for (int i = 0; i < 16; i++) a.x[i] = 0x1111111111111111u * (uint64_t)i + 7;
        for (int i = 0; i < 64; i++) a.q[i] = 0x0123456789abcdefu * (uint64_t)(i + 1);
        memcpy(&a.x[2], plain + 256, 16), a.x[1] = 24, b = a;
        a.x[0] = (uint64_t)(uintptr_t)(plain + 256), b.x[0] = (uint64_t)(uintptr_t)(g_mem + 256);
        const uint64_t faults = *(volatile uint64_t *)&g_faults[1];
        g_cases[n].run(&a), g_cases[n].run(&b);
        if (n != 32) b.x[0] += (uint64_t)(uintptr_t)plain - (uint64_t)(uintptr_t)g_mem;
        const int same = !memcmp(&a, &b, sizeof a) && !memcmp(plain, there, 1024);
        if (!same || *(volatile uint64_t *)&g_faults[1] != faults + 1 + (n >= 46)) bad++, printf("%s: %s, %llu faults\n", g_cases[n].is, same ? "same" : "not the same", (unsigned long long)(g_faults[1] - faults));
    }
    assert(!g_lost);

    // Reading a word and then writing another beside it is no conflict; writing the same is.
    uint64_t *w = (uint64_t *)(void *)(g_mem + 8192);
    reads(w), reads(w + 4), writes_(w + 8);
    reads((const uint64_t *)(void *)(g_mem + 3 * UNIT)); // on a page that isn't watched closely yet
    phase(OVERLAP_GOES_ON);
    assert(g_phase == 2);
    const uint32_t before = pairs(), lasts = count(1);
    writes_(w + 1), writes_(w + 5), assert(pairs() == before);
    writes_(w + 4), assert(pairs() == before + 1 && count(1) == lasts + 1);
    reads(w + 8), assert(pairs() == before + 2);
    writes_(w + 8), assert(pairs() == before + 3);
    writes_(w + 8), reads(w + 8), assert(pairs() == before + 3 && count(1) == lasts + 3); // from then on it is the update's own
    assert(!((volatile uint8_t *)g_range[0].close)[3]);
    writes_((uint64_t *)(void *)(g_mem + 3 * UNIT)), assert(((volatile uint8_t *)g_range[0].close)[3]);
    assert(*(uint64_t *)(void *)(g_range[0].alias + 8192 + 32) == 5);
    const uint64_t t0 = os_monotonic_ns();
    phase(OVERLAP_SIGNALS);
    assert(!g_phase && os_monotonic_ns() >= t0 && os_monotonic_ns() < t0 + 1000000000);
    *(volatile uint64_t *)w = 1; // open again
    char path[100], line[1000];
    snprintf(path, sizeof path, "%s/watch-0.txt", folder);
    FILE *f = fopen(path, "r");
    int uses = 0, last = 0;
    while (f && fgets(line, sizeof line, f)) uses += !strncmp(line, "use\t", 4), last += !strncmp(line, "last\t", 5);
    assert(f && uses == (int)before + 3 && last == (int)lasts + 3), fclose(f), unlink(path), rmdir(folder);
    if (bad) return printf("%d of %d instructions differ\n", bad, CASES), 1;
    printf("ok: %d kinds of instructions, pairs told apart to 8 bytes\n", CASES);
    return 0;
}
