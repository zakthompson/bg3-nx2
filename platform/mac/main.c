// Test harness: runs the game's translated code on an Apple Silicon Mac, with the same engine, runtime and linked image
// as the console. For finding faults without the console; it isn't meant for playing.
//
//   bg3-mac <game folder> <linked image> <folder for saves and settings> [arguments for the game]
#include "bg3_cpu.h"
#include "../os/os.h"
#include <errno.h>
#include <mach-o/dyld.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/ucontext.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
extern char g_bg3_nxi_path[512];
const char *bg3_thread_name(void);

// The game's code only works at 0x140000000, which is free when macOS doesn't randomise addresses.
static int without_aslr(char **argv, int tries) {
    char self[1024];
    uint32_t n = sizeof self;
    _NSGetExecutablePath(self, &n);
    posix_spawnattr_t a;
    posix_spawnattr_init(&a);
    posix_spawnattr_setflags(&a, 0x0100 /* _POSIX_SPAWN_DISABLE_ASLR */ | POSIX_SPAWN_SETEXEC);
    char count[8];
    snprintf(count, sizeof count, "%d", tries);
    setenv("BG3_MAC_CHILD", count, 1);
    int e = posix_spawn(NULL, self, NULL, &a, argv, environ);
    fprintf(stderr, "couldn't restart without address randomisation: %s\n", strerror(e));
    return 1;
}

static void crashed(int sig, siginfo_t *si, void *context) {
    static int busy;
    if (__atomic_exchange_n(&busy, 1, __ATOMIC_ACQ_REL)) for (;;) pause();
    const _STRUCT_ARM_THREAD_STATE64 *h = &((ucontext_t *)context)->uc_mcontext->__ss;
    size_t off = 0;
    uint64_t pc = __darwin_arm_thread_state64_get_pc(*h), lr = __darwin_arm_thread_state64_get_lr(*h);
    uint64_t fn = w64_jit_lookup_host_pc(pc, &off);
    Bg3ThreadState *ts = bg3_current_thread();
    fprintf(stderr, "\n[crash] signal %d at address %p, thread %s\n", sig, si->si_addr, bg3_thread_name());
    fprintf(stderr, "[crash] pc 0x%llx: game function 0x%llx + 0x%zx of translated code\n", pc, fn, off);
    static const char *const name[] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"};
    for (int i = 0; i < 16; i++) fprintf(stderr, "  %-3s %016llx%s", name[i], fn ? h->__x[i] : ts ? ts->cpu.r[i] : 0, i % 4 == 3 ? "\n" : "");
    if (!fn && ts) {
        const char *import = bg3_tramp_name(ts->cpu.rip);
        fprintf(stderr, "[crash] in host code (lr 0x%llx: game function 0x%llx); last import %s\n", lr, w64_jit_lookup_host_pc(lr, &off), import ? import : "unknown");
    }
    // Return addresses on the game's stack, as far as they can be told from other numbers.
    const Bg3ElfImage *img = bg3_elf_get_image(0);
    uint64_t sp = fn ? h->__x[4] : ts ? ts->cpu.r[R_RSP] : 0;
    if (sp && img && ts && sp >= (uint64_t)ts->stack_mem && sp < (uint64_t)ts->stack_mem + ts->stack_size) {
        uint64_t end = (uint64_t)ts->stack_mem + ts->stack_size;
        fprintf(stderr, "[crash] stack:");
        for (int found = 0; sp < end && found < 24; sp += 8) {
            uint64_t v = *(uint64_t *)sp;
            if (v < img->base || v >= img->base + img->map_size) continue;
            const uint8_t *p = (const uint8_t *)v;
            if (p[-5] != 0xe8 && p[-2] != 0xff && p[-3] != 0xff && p[-6] != 0xff) continue; // not after a call
            fprintf(stderr, " %llx", v);
            found++;
        }
        fputc('\n', stderr);
    }
    _exit(128 + sig);
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: bg3-mac <game folder> <linked image> <folder for saves and settings> [arguments]\n");
        return 2;
    }
    // Even then something of macOS's own is there now and again, so try a few times.
    const char *tries = getenv("BG3_MAC_CHILD");
    void *there = tries ? os_map_fixed(0x140000000, 0x18100000) : NULL;
    if (there) munmap(there, 0x18100000);
    else if (!tries || atoi(tries) < 20) return without_aslr(argv, tries ? atoi(tries) + 1 : 1);
    setvbuf(stderr, NULL, _IOLBF, 0);

    stack_t alt = {.ss_sp = malloc(1 << 16), .ss_size = 1 << 16};
    sigaltstack(&alt, NULL);
    struct sigaction sa = {.sa_sigaction = crashed, .sa_flags = SA_SIGINFO | SA_ONSTACK};
    const int fatal[] = {SIGSEGV, SIGBUS, SIGILL, SIGABRT, SIGTRAP, SIGFPE};
    for (size_t i = 0; i < sizeof fatal / sizeof *fatal; i++) sigaction(fatal[i], &sa, NULL);
    struct rlimit files = {760, 760};
    setrlimit(RLIMIT_NOFILE, &files);

    static char game[512], user[512], bin[600], exe[640];
    if (!realpath(argv[1], game) || !realpath(argv[2], g_bg3_nxi_path) || !realpath(argv[3], user)) {
        perror("paths");
        return 2;
    }
    snprintf(bin, sizeof bin, "%s/bin", game);
    snprintf(exe, sizeof exe, "%s/bg3", bin);
    if (bg3_elf_load_all(bin, "")) return 1;

    char *args[16] = {exe};
    int n = 1;
    for (int i = 4; i < argc && n < 15; i++) args[n++] = argv[i];
    return bg3_elf_run_main(game, user, n, args);
}

// Rust's precompiled `alloc` names this, though nothing unwinds.
void rust_eh_personality(void) {}

// ---- What the runtime expects from its platform
void *bg3_android_get_window(void) { return NULL; }
void bg3_android_get_surface_size(int *w, int *h) { *w = 1280, *h = 720; }
void bg3_android_audio_init(int rate, int channels) { fprintf(stderr, "[audio] %d Hz, %d channels\n", rate, channels); }
void bg3_android_audio_write(const float *samples, int frames) { (void)samples, (void)frames; }
uint32_t bg3_android_audio_writable_frames(void) { return 0; }
uint32_t bg3_android_audio_underruns(void) { return 0; }
void bg3_android_audio_shutdown(void) {}
