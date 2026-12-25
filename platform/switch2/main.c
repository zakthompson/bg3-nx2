// The console program. Each start makes a new folder sdmc:/bg3-nx2/logs/<number>, with everything it prints in bg3.txt and
// a picture of the screen every 20 s.
//
//   sdmc:/bg3-nx2/game/bin, game/Data   the Linux version of the game
//   sdmc:/bg3-nx2/bg3.nxi               its translated code
//   sdmc:/bg3-nx2/user                  saves and settings
#include "bg3_cpu.h"
#include "switch2.h"
#include "../os/first_settings.h"
#include "../os/os.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <switch.h>

#define ROOT "/bg3-nx2" // without "sdmc:", as the game expects paths to start with a slash
extern char g_bg3_nxi_path[512];
const char *bg3_thread_name(void);
void bg3_print_stack(const Bg3ThreadState *ts, uint64_t sp);
u32 __nx_applet_exit_mode = 0;
// The loader stays attached as a debugger, and by default a fault then ends the program without the handler below.
u32 __nx_exception_ignoredebug = 1;
alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof __nx_exception_stack;

// After a crash: say where, in the game's own addresses. The log is synced, because nothing runs after this.
void __libnx_exception_handler(ThreadExceptionDump *d) {
    size_t off = 0;
    uint64_t fn = w64_jit_lookup_host_pc(d->pc.x, &off);
    Bg3ThreadState *ts = bg3_current_thread();
    fprintf(stderr, "\n[crash] error 0x%x at address 0x%lx, thread %s\n", d->error_desc, d->far.x, bg3_thread_name());
    fprintf(stderr, "[crash] pc 0x%lx: game function 0x%lx + 0x%zx of translated code\n", d->pc.x, fn, off);
    static const char *const name[] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"};
    for (int i = 0; i < 16; i++) fprintf(stderr, "  %-3s %016lx%s", name[i], fn ? d->cpu_gprs[i].x : ts ? ts->cpu.r[i] : 0, i % 4 == 3 ? "\n" : "");
    if (!fn && ts) {
        const char *import = bg3_tramp_name(ts->cpu.rip);
        fprintf(stderr, "[crash] in host code (lr 0x%lx); last import %s\n", d->lr.x, import ? import : "unknown");
    }
    fflush(stderr);
    fsync(STDERR_FILENO); // the next part reads a file, and could wait for ever if this thread was doing that
    if (ts) bg3_print_stack(ts, fn ? d->cpu_gprs[4].x : ts->cpu.r[R_RSP]);
    fflush(stderr);
    fsync(STDERR_FILENO);
}
// The C library's would end the program without a word.
void abort(void) {
    __builtin_trap(); // to the above
}

// Lines like BG3_CPUS=8 in settings.txt become environment variables, for experiments without a new build. Holding ZL or
// ZR during the start reads settings-zl.txt or settings-zr.txt after it.
static void read_settings(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    fprintf(stderr, "[main] settings from %s\n", path);
    char line[256];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *value = strchr(line, '=');
        if (line[0] == '#' || !value || value == line) continue;
        *value++ = 0;
        setenv(line, value, 1);
        fprintf(stderr, "[main] setting %s=%s\n", line, value);
    }
    fclose(f);
}
static u64 held_buttons(void) {
    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeAny(&pad);
    u64 held = 0;
    for (int i = 0; i < 20; i++) { // controllers need a moment to report
        padUpdate(&pad);
        held |= padGetButtons(&pad);
        svcSleepThread(10000000);
    }
    return held;
}
// The game didn't start, so nothing else draws on the screen: say so, or it looks as if nothing happened.
static void show_failure(const char *log) {
    consoleInit(NULL);
    printf("\n  Baldur's Gate 3 couldn't start.\n\n");
    if (switch2_address_taken()) printf("  The system happened to use the addresses that the game needs. They change with each\n"
                                        "  start of the homebrew menu: close it with HOME, open it again, and try once more.\n\n");
    printf("  The end of %s:\n\n", log);
    FILE *f = fopen(log, "r");
    char line[256];
    long size = f && !fseek(f, 0, SEEK_END) ? ftell(f) : 0;
    if (f) fseek(f, size > 1500 ? size - 1500 : 0, SEEK_SET);
    while (f && fgets(line, sizeof line, f)) printf("  %s", line);
    if (f) fclose(f);
    printf("\n  Press + to close.\n");
    PadState pad;
    padInitializeAny(&pad);
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        consoleUpdate(NULL);
    }
    consoleExit(NULL);
}
int main(void) {
    chdir("sdmc:/");
    mkdir(ROOT, 0777);
    mkdir(ROOT "/logs", 0777);
    mkdir(ROOT "/user", 0777);
    static char logs[64], text[80];
    int n = 1;
    do snprintf(logs, sizeof logs, ROOT "/logs/%d", n);
    while (mkdir(logs, 0777) && errno == EEXIST && ++n);
    snprintf(text, sizeof text, "%s/bg3.txt", logs);
    if (!freopen(text, "w", stderr)) return 1;
    setvbuf(stderr, NULL, _IOLBF, 0);
    read_settings(ROOT "/settings.txt");
    u64 held = held_buttons();
    if (held & HidNpadButton_ZL) read_settings(ROOT "/settings-zl.txt");
    if (held & HidNpadButton_ZR) read_settings(ROOT "/settings-zr.txt");
    // The game's allocator. It asks for memory 1 GB at a time, which here is taken at once and in full; so 64 MB (in KB).
    // It also hands back what it doesn't use, which the system can't take in pieces; so not that (-1).
    setenv("MIMALLOC_ARENA_RESERVE", "65536", 0);
    setenv("MIMALLOC_PURGE_DELAY", "-1", 0);
    setenv("BG3_SHOT_DIR", logs, 0);
    setenv("BG3_VK_PROFILE", "2", 0); // for as long as the graphics chip is what holds it back
    setenv("BG3_SHOT_EVERY", "20", 0);
    setenv("BG3_SHOW_FPS", "1", 0); // while we measure
    setenv("BG3_VK_CHIP_ONLY", "1", 0);
    switch2_start_monitor();
    snprintf(g_bg3_nxi_path, 512, ROOT "/bg3.nxi");
    fprintf(stderr, "[main] applet type %d, %llu MiB in all, %llu MiB free, %d cores\n", appletGetAppletType(),
            (unsigned long long)os_total_memory() >> 20, (unsigned long long)os_free_memory() >> 20, os_cpu_count());
    bg3_first_settings(ROOT "/user");
    static char exe[] = ROOT "/game/bin/bg3";
    static char no_reporter[] = "--no-crash-reporter"; // a second process, which there can't be
    char *args[8] = {exe, no_reporter};
    int count = 2;
    char *more = getenv("BG3_ARGS"); // for the game, with spaces between them
    for (char *a = more ? strtok(more, " ") : NULL; a && count < 7; a = strtok(NULL, " ")) args[count++] = a;
    int failed = bg3_elf_load_all(ROOT "/game/bin", "");
    int r = failed ? 1 : bg3_elf_run_main(ROOT "/game", ROOT "/user", count, args);
    fprintf(stderr, "[main] ended with %d\n", r);
    fflush(stderr);
    fsync(STDERR_FILENO);
    if (failed) show_failure(text);
    os_exit(r);
}

// Rust's precompiled `alloc` names this, though nothing unwinds.
void rust_eh_personality(void) {}

// ---- What the runtime expects from its platform
void *bg3_android_get_window(void) { return NULL; }
void bg3_android_get_surface_size(int *w, int *h) { *w = 1280, *h = 720; }
