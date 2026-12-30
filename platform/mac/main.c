// Test harness: runs the game's translated code on an Apple Silicon Mac, with the same engine, runtime and linked image
// as the console. For finding faults without the console; it isn't meant for playing.
//
//   bg3-mac <game folder> <linked image> <folder for saves and settings> [arguments for the game]
#include "../../runtime/src/translate.h"
#include "../os/save_sender.h"
#include "../../runtime/src/overlap.h"
#include "bg3_cpu.h"
#include "../os/archive_cache.h"
#include "../os/first_settings.h"
#include "../os/temp_saves.h"
#include "../os/os.h"
#include <dlfcn.h>
#include <fcntl.h>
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

#include "../os/pieces.h"
void *lx_mmap(void *at, size_t len, int prot, int flags, int fd, int64_t off);
#include "touch.h"
#include "watch.h"

extern char **environ;
extern char g_bg3_nxi_path[512];
const char *bg3_thread_name(void);
void bg3_print_stack(const Bg3ThreadState *ts, uint64_t sp);
void bg3_list_threads(void);

static void list(int sig) { // kill -USR1
    (void)sig;
    char text[256];
    archive_report(text, sizeof text);
    fprintf(stderr, "[files] %s\n", text);
    bg3_list_threads();
    bg3_overlap_tell();
}

static void snapshot(int sig) { // kill -USR2: the game's memory into BG3_SNAPSHOT, for tools/heap.py. It holds the game's data: never commit it
    (void)sig;
    const char *path = getenv("BG3_SNAPSHOT");
    const int file = path ? open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600) : -1;
    if (file < 0) return;
    touch_end();
    const uint64_t image = 0x140000000, size = 126 << 20; // first the game's own data, which says what kind an object is
    const int bad = write(file, &image, 8) != 8 || write(file, &size, 8) != 8 || write(file, (void *)image, size) != (ssize_t)size || pieces_snapshot(file);
    close(file);
    fprintf(stderr, "[mem] snapshot: %s\n", bad ? "failed" : "written");
}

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
    if ((sig == SIGSEGV || sig == SIGBUS) && (touch_fault(si->si_addr, __darwin_arm_thread_state64_get_pc(((ucontext_t *)context)->uc_mcontext->__ss), __darwin_arm_thread_state64_get_lr(((ucontext_t *)context)->uc_mcontext->__ss)) || watch_fault(si, context))) return;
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
    if (!fn) { // which library, and who called it there
        uint64_t frame = __darwin_arm_thread_state64_get_fp(*h), at = pc, next = lr;
        for (int i = 0; i < 12 && at; i++) {
            Dl_info d;
            if (dladdr((void *)(uintptr_t)at, &d) && d.dli_fname) {
                const char *file = strrchr(d.dli_fname, '/');
                fprintf(stderr, "    %s %s + 0x%llx (at 0x%llx of the file)\n", file ? file + 1 : d.dli_fname, d.dli_sname ? d.dli_sname : "?", at - (uint64_t)(uintptr_t)d.dli_saddr, at - (uint64_t)(uintptr_t)d.dli_fbase);
            } else fprintf(stderr, "    0x%llx\n", at);
            if (i == 0) { at = next; continue; }
            const uint64_t *f = (const uint64_t *)(uintptr_t)frame;
            if (!frame || frame & 15) break;
            frame = f[0], at = f[1] & 0x7fffffffffull;
        }
    }
    if (ts) bg3_print_stack(ts, fn ? h->__x[4] : ts->cpu.r[R_RSP]);
    _exit(128 + sig);
}

bool os_network(int on) { (void)on; return true; }
extern void (*lx_save_written)(void), (*lx_save_deleted)(const char *path), (*bg3_before_exit)(void);
static void finish_saves(void) { save_sender_finish(40); }
int main(int argc, char **argv) {
    // --translate <folder with the three program files> <output.nxi> <threads>: what the console does at its first start
    if (argc == 5 && !strcmp(argv[1], "--translate")) return bg3_translate(argv[2], argv[3], atoi(argv[4])) != 0;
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
    signal(SIGUSR1, list);
    signal(SIGUSR2, snapshot);
    touch_game_function = w64_jit_lookup_host_pc;
    signal(SIGINFO, touch_order);
    signal(SIGWINCH, touch_order);
    struct rlimit files = {760, 760};
    setrlimit(RLIMIT_NOFILE, &files);

    static char game[512], user[512], bin[600], exe[640];
    if (!realpath(argv[1], game) || !realpath(argv[2], g_bg3_nxi_path) || !realpath(argv[3], user)) {
        perror("paths");
        return 2;
    }
    snprintf(bin, sizeof bin, "%s/bin", game);
    snprintf(exe, sizeof exe, "%s/bg3", bin);
    if (watch_wanted()) lx_mmap(NULL, 1 << 14, 3, 0x22, -1, 0); // this starts it, and the hooks are put in while loading
    if (bg3_elf_load_all(bin, "")) return 1;
    if (getenv("BG3_LOAD_ONLY")) return 0; // tools/test_hooks.sh
    watch_globals((uint8_t *)0x147af8000, 0x147dd8000 - 0x147af8000); // .data and .bss

    char *args[16] = {exe};
    int n = 1;
    for (int i = 4; i < argc && n < 15; i++) args[n++] = argv[i];
    bg3_first_settings(user);
    bg3_temp_saves(user);
    // BG3_CLOUD=<file with the sign-in>, BG3_CLOUD_STATE=<sync.txt>: saves go to the real Steam cloud, as on the console
    if (getenv("BG3_CLOUD") && getenv("BG3_CLOUD_STATE")) {
        save_sender_start(getenv("BG3_CLOUD"), user, getenv("BG3_CLOUD_STATE"));
        lx_save_written = save_sender_written, lx_save_deleted = save_sender_deleted, bg3_before_exit = finish_saves;
    }
    return bg3_elf_run_main(game, user, n, args);
}

// Rust's precompiled `alloc` names this, though nothing unwinds.
void rust_eh_personality(void) {}

// ---- What the runtime expects from its platform
void *bg3_android_get_window(void) { return NULL; }
// BG3_OUTPUT=<seconds>:<w>x<h>[,<seconds>:<w>x<h>...]: from so many seconds after the start on the output has this size, as when the console is docked
void bg3_android_get_surface_size(int *w, int *h) {
    static uint64_t start;
    const uint64_t now = os_monotonic_ns() / 1000000000;
    if (!start) start = now;
    *w = 1280, *h = 720;
    int after, a, b, n;
    for (const char *s = getenv("BG3_OUTPUT"); s && sscanf(s, "%d:%dx%d%n", &after, &a, &b, &n) == 3; s += n + (s[n] == ',')) if (now - start >= (uint64_t)after) *w = a, *h = b;
}
