// The console program. For now it runs the game's code up to where it needs a display, with everything it prints in
// sdmc:/bg3-nx2/logs/bg3.txt.
//
//   sdmc:/bg3-nx2/game/bin, game/Data   the Linux version of the game
//   sdmc:/bg3-nx2/bg3.nxi               its translated code
//   sdmc:/bg3-nx2/user                  saves and settings
#include "bg3_cpu.h"
#include "../os/os.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <switch.h>

#define ROOT "sdmc:/bg3-nx2"
extern char g_bg3_nxi_path[512];
const char *bg3_thread_name(void);
u32 __nx_applet_exit_mode = 0;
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
    fsync(STDERR_FILENO);
}

int main(void) {
    mkdir(ROOT, 0777);
    mkdir(ROOT "/logs", 0777);
    mkdir(ROOT "/user", 0777);
    if (!freopen(ROOT "/logs/bg3.txt", "w", stderr)) return 1;
    setvbuf(stderr, NULL, _IOLBF, 0);
    appletSetCpuBoostMode(ApmCpuBoostMode_Normal);
    snprintf(g_bg3_nxi_path, 512, ROOT "/bg3.nxi");
    fprintf(stderr, "[main] applet type %d, %llu MiB in all, %llu MiB free, %d cores\n", appletGetAppletType(),
            (unsigned long long)os_total_memory() >> 20, (unsigned long long)os_free_memory() >> 20, os_cpu_count());
    static char exe[] = ROOT "/game/bin/bg3";
    char *args[] = {exe, NULL};
    int r = bg3_elf_load_all(ROOT "/game/bin", "") ? 1 : bg3_elf_run_main(ROOT "/game", ROOT "/user", 1, args);
    fprintf(stderr, "[main] ended with %d\n", r);
    fflush(stderr);
    fsync(STDERR_FILENO);
    return r;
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
