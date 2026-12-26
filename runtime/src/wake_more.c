// The game's workers sleep when there is nothing to do, and one thread, WorkerThreadScheduler, wakes them: it counts the jobs in the queues and lets
// the first so many workers run. It doesn't look whether those are at work already. With one job in the queue and the first worker busy for some
// milliseconds nobody takes it, though three others sleep. (Log 145: 1.2 ms of each frame there was such a job and a sleeping worker.)
//
//   BG3_WAKE_MORE=1  as many as there are jobs, and besides those that were let run before: when a job is still in the queue, they are busy. The
//                    scheduler looks again and again for 0.1 ms after each job, so it soon reaches one that sleeps. With an empty queue nothing
//                    changes. With BG3_AB=wake:<seconds> in turns with the game's own way.
//
// Only for the High workers. The jump replaces four instructions between the counting and the loop over the workers:
//   tst w0, w0 (all workers); b.le <behind the loop>; sxtw x14, w15 (how many to let run); mov w12, #0
#include "wake_more.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, AT = 0x1d8, GO_ON = 0x1e8, BEHIND = 0x294 };
static const uint64_t FN = 0x1477050f0;
static const uint32_t is[4] = {0x6a00001f, 0x540005cd, 0x93407dee, 0x5280000c};
uint64_t bg3_wake_go_on, bg3_wake_behind;
uint32_t bg3_wake_way, bg3_wake_count; // whether more are woken; how often more were
extern char bg3_wake_hook[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define PAGE(r, s) "adrp " r ", _" s "@PAGE\n"
#define LOW(s) "_" s "@PAGEOFF"
#else
#define SYM(s) s
#define PAGE(r, s) "adrp " r ", " s "\n"
#define LOW(s) ":lo12:" s
#endif
// Free here: x16, x17, x22, x23 and v16, the translator's own. x3 is the scheduler's object, +0x168 a bit for each worker that is let run.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_wake_hook") "\n" SYM("bg3_wake_hook") ":\n"
        "tst w0, w0\n b.le 2f\n sxtw x14, w15\n mov w12, #0\n"
        PAGE("x16", "bg3_wake_way") "ldr w17, [x16, " LOW("bg3_wake_way") "]\n cbz w17, 1f\n cbz w15, 1f\n"
        "ldrh w22, [x3, #0x168]\n fmov s16, w22\n cnt v16.8b, v16.8b\n addv b16, v16.8b\n fmov w22, s16\n cbz w22, 1f\n"
        "add w22, w22, w15\n cmp w22, w0\n csel w22, w22, w0, lt\n sxtw x14, w22\n"
        PAGE("x16", "bg3_wake_count") "ldr w17, [x16, " LOW("bg3_wake_count") "]\n add w17, w17, #1\n str w17, [x16, " LOW("bg3_wake_count") "]\n"
        "1: " PAGE("x16", "bg3_wake_go_on") "ldr x16, [x16, " LOW("bg3_wake_go_on") "]\n br x16\n"
        "2: " PAGE("x16", "bg3_wake_behind") "ldr x16, [x16, " LOW("bg3_wake_behind") "]\n br x16\n");

int bg3_wake_more_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_WAKE_MORE");
    if (!e || !atoi(e)) return 0;
    const Fn *f = (const Fn *)(const void *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != FN) i++;
    if (i == fns || (uint64_t)f[i].off + BEHIND > code_size || memcmp(code + f[i].off + AT, is, sizeof is)) {
        fprintf(stderr, "[wake] the game's code isn't what was expected; it wakes its workers its own way\n");
        return 0;
    }
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t to = (uint64_t)(uintptr_t)bg3_wake_hook;
    bg3_wake_go_on = runs_at + f[i].off + GO_ON, bg3_wake_behind = runs_at + f[i].off + BEHIND, bg3_wake_way = 1;
    memcpy(code + f[i].off + AT, jump, 8), memcpy(code + f[i].off + AT + 8, &to, 8);
    fprintf(stderr, "[wake] a job that waits wakes a worker that sleeps\n");
    return 1;
}
void bg3_wake_more_frame(void) {
    static uint32_t frame;
    if (!bg3_wake_go_on) return;
    __atomic_store_n(&bg3_wake_way, !bg3_ab_off("wake"), __ATOMIC_RELAXED);
    if (++frame % 300 == 0) fprintf(stderr, "[wake] let more run than there were jobs %u times in 300 frames\n", __atomic_exchange_n(&bg3_wake_count, 0, __ATOMIC_RELAXED));
}
