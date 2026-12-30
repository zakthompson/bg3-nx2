// Every so often the main thread asks the sound engine which speakers there are (AK::SoundEngine::GetSpeakerConfiguration, only to tell more than
// two channels from two). For that it takes the lock that the sound thread holds while it computes the next piece of sound, and waits
// up to 8 ms for a number that hardly ever changes: in 34 of 417 pictures that the processor was late with, for more than 2 ms (log 544, Act 3).
//
//   BG3_SPEAKERS=1  when the lock is taken, the last answer will do. When it is free, the answer is read as the game reads it.
//                   With BG3_AB=speakers:<seconds> in turns with waiting.
//                =2  also tells how long the waits are in the turns with waiting: there our code takes the lock first and gives it back
//
// Only for the main output, the one the game asks about (device 0); anything else, and the time before the first answer, goes the game's own way.
// The hook is behind the check whether there is a sound engine at all, before the lock.
#include "speakers.h"
#include "vk_ab.h"
#include "../../platform/os/os.h"
#include "../../platform/os/sync.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, CHECKED = 0x28, ASKS = 0x38, DONE = 0xb8, // in the function's code
       NEXT = 0x20, OUTPUT = 0x4d0, CHANNELS = 0x60, OWN_CHANNELS = 0x4e8, MAIN = 0x565 }; // in what is known about an output
static const uint64_t SPEAKERS = 0x1440e6c60, LOCK = 0x147b645b8, OUTPUTS = 0x147b648e8;
static const uint32_t checked[4] = {0x52800003 /* mov w3, #0 */, 0x7100041f /* cmp w0, #1 */, 0x54000441 /* b.ne DONE */, 0x91001c87 /* add x7, x4, #7 */};
static const uint32_t done[2] = {0x2a0303e0 /* mov w0, w3 */, 0x91002084 /* add x4, x4, #8 */};
extern uint64_t g_bg3_moved;
uint64_t bg3_speakers_asks, bg3_speakers_done;
extern char bg3_speakers_hook[];
static int g_way;

static uint32_t answer(void) { // as the game does it, with the lock held
    const uint8_t *o = *(const uint8_t *const *)(uintptr_t)(OUTPUTS + g_bg3_moved);
    while (o && !o[MAIN]) o = *(const uint8_t *const *)(o + NEXT);
    if (!o || !*(const uint64_t *)(o + OUTPUT)) return 0;
    const uint32_t c = *(const uint32_t *)(o + CHANNELS);
    return (c & 0xf00) == 0x300 ? *(const uint32_t *)(o + OWN_CHANNELS) : c;
}
static void time_it(GuestMutex *lock) { // only the main thread asks, but for a few times while loading
    static uint32_t asked, long_ones;
    static uint64_t sum, most;
    const uint64_t t0 = os_monotonic_ns();
    if (gm_lock(lock)) return;
    gm_unlock(lock);
    const uint64_t t = os_monotonic_ns() - t0;
    sum += t, most = t > most ? t : most, long_ones += t > 2000000;
    if (++asked % 100) return;
    fprintf(stderr, "[speakers] with waiting: asked %u times, waited %.1f ms in all, %u times for more than 2 ms, %.1f at most\n", asked, (double)sum / 1e6, long_ones, (double)most / 1e6);
}
__attribute__((used)) int64_t bg3_speakers(uint64_t device) { // below 0: the game's own way
    static int64_t last = -1;
    static uint32_t asked, taken;
    GuestMutex *lock = (GuestMutex *)(uintptr_t)(LOCK + g_bg3_moved);
    if (device) return -1;
    if (bg3_ab_off("speakers")) {
        if (g_way == 2) time_it(lock);
        return -1;
    }
    const uint32_t n = __atomic_add_fetch(&asked, 1, __ATOMIC_RELAXED);
    int64_t a;
    if (gm_trylock(lock)) __atomic_add_fetch(&taken, 1, __ATOMIC_RELAXED), a = __atomic_load_n(&last, __ATOMIC_RELAXED);
    else __atomic_store_n(&last, a = answer(), __ATOMIC_RELAXED), gm_unlock(lock);
    if (!(n % 500)) fprintf(stderr, "[speakers] asked %u times, %u of them while the sound engine was busy; the answer is %llx\n", n, __atomic_load_n(&taken, __ATOMIC_RELAXED), (unsigned long long)a);
    return a;
}

#ifdef __APPLE__
#define SYM(s) "_" s
#define TO(s) "adrp x16, _" s "@PAGE\n ldr x16, [x16, _" s "@PAGEOFF]\n br x16\n"
#else
#define SYM(s) s
#define TO(s) "adrp x16, " s "\n ldr x16, [x16, :lo12:" s "]\n br x16\n"
#endif
// The game has just come back from a call: of its registers only x3 to x5 and x12 to x15 count, and x3 is set here. The device is in x14.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_speakers_hook") "\n" SYM("bg3_speakers_hook") ":\n"
        "mov w3, #0\n cmp w0, #1\n b.ne 1f\n"
        "stp x4, x5, [sp, #-64]!\n stp x12, x13, [sp, #16]\n stp x14, x15, [sp, #32]\n str x30, [sp, #48]\n"
        "mov x0, x14\n bl " SYM("bg3_speakers") "\n"
        "ldp x12, x13, [sp, #16]\n ldp x14, x15, [sp, #32]\n ldr x30, [sp, #48]\n ldp x4, x5, [sp], #64\n mov w3, #0\n"
        "tbnz x0, #63, 2f\n mov w3, w0\n"
        "1: " TO("bg3_speakers_done") "2: add x7, x4, #7\n" TO("bg3_speakers_asks"));

int bg3_speakers_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_SPEAKERS");
    if (!e || !atoi(e)) return 0;
    const Fn *f = (const Fn *)(const void *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != SPEAKERS) i++;
    uint8_t *start = i < fns && (uint64_t)f[i].off + DONE + sizeof done <= code_size ? code + f[i].off : NULL;
    if (!start || memcmp(start + CHECKED, checked, sizeof checked) || memcmp(start + DONE, done, sizeof done)) {
        fprintf(stderr, "[speakers] the question for the speakers isn't what was expected; it stays as it was\n");
        return 0;
    }
    g_way = atoi(e);
    bg3_speakers_asks = runs_at + f[i].off + ASKS, bg3_speakers_done = runs_at + f[i].off + DONE;
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t to = (uint64_t)(uintptr_t)bg3_speakers_hook;
    memcpy(start + CHECKED, jump, 8), memcpy(start + CHECKED + 8, &to, 8);
    fprintf(stderr, "[speakers] the main thread doesn't wait for the sound engine to be told about them\n");
    return 1;
}
