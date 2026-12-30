// The question for the speakers: a stand-in for the game's function, and another thread that keeps the sound engine's lock.
#include "../platform/os/os.h"
#include "../runtime/src/speakers.c"
#include <assert.h>
#include <pthread.h>

static int g_off;
int bg3_ab_off(const char *name) { return !strcmp(name, "speakers") && g_off; }
uint64_t g_bg3_moved;
static uint64_t g_code, g_stack[16];
static _Alignas(16) uint8_t g_data[0x1000]; // stands for the game's from LOCK on
static uint8_t g_outputs[2][0x600];
enum { ASKED = 0x777 }; // what the stand-in gives when it goes the game's own way

static uint32_t ask(uint64_t device, uint32_t there) { // there: what the check for a sound engine says
    register uint64_t x0 __asm__("x0") = there, x1 __asm__("x1") = 1, x2 __asm__("x2") = 2, x3 __asm__("x3") = 3, x4 __asm__("x4") = (uint64_t)(uintptr_t)(g_stack + 8);
    register uint64_t x5 __asm__("x5") = 5, x6 __asm__("x6") = 6, x7 __asm__("x7") = 7, x8 __asm__("x8") = 8, x9 __asm__("x9") = g_code, x10 __asm__("x10") = 10, x11 __asm__("x11") = 11;
    register uint64_t x12 __asm__("x12") = 12, x13 __asm__("x13") = 13, x14 __asm__("x14") = device, x15 __asm__("x15") = 15;
    __asm__ volatile("blr x9" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7), "+r"(x8), "+r"(x9), "+r"(x10), "+r"(x11), "+r"(x12), "+r"(x13), "+r"(x14), "+r"(x15)
                     :: "x16", "x17", "x22", "x23", "x30", "cc", "memory", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26",
                        "v27", "v28", "v29", "v30", "v31");
    const uint64_t a = x0, kept[] = {x5, x12, x13, x14, x15}, want[] = {5, 12, 13, device, 15};
    assert(x4 == (uint64_t)(uintptr_t)(g_stack + 9) && !memcmp(kept, want, sizeof want)); // the stand-in, too, takes 8 bytes off
    assert(a >> 32 == 0);
    return (uint32_t)a;
}
static int g_step;
static void *busy(void *lock) {
    assert(!gm_lock(lock));
    __atomic_store_n(&g_step, 1, __ATOMIC_RELEASE);
    while (__atomic_load_n(&g_step, __ATOMIC_ACQUIRE) != 2) os_yield();
    assert(!gm_unlock(lock));
    return NULL;
}
static pthread_t keep(void *lock) {
    pthread_t t;
    g_step = 0;
    assert(!pthread_create(&t, NULL, busy, lock));
    while (__atomic_load_n(&g_step, __ATOMIC_ACQUIRE) != 1) os_yield();
    return t;
}
static void let_go(pthread_t t) { __atomic_store_n(&g_step, 2, __ATOMIC_RELEASE), pthread_join(t, NULL); }
static void set(uint8_t *o, uint32_t at, uint64_t v, int bytes) { memcpy(o + at, &v, (size_t)bytes); }

int main(void) {
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    Fn *f = (Fn *)(void *)(meta + HEADER);
    f[0] = (Fn){SPEAKERS - 0x100, 0, 0}, f[1] = (Fn){SPEAKERS, 0x100, 0};
    OsCode code;
    assert(!os_code_alloc(&code, 0x4000));
    uint32_t *w = (uint32_t *)(void *)(code.rw + 0x100);
    const uint64_t at = (uint64_t)(uintptr_t)code.exec;
    for (int i = 0; i < DONE / 4; i++) w[i] = 0xd503201f; // nop
    w[ASKS / 4] = 0x5280eee3; // mov w3, #ASKED
    memcpy(w + DONE / 4, done, sizeof done), w[DONE / 4 + 2] = 0xd65f03c0; // ret
    assert(!bg3_speakers_code(meta, 2, code.rw, 0x4000, at)); // nobody asked for it
    setenv("BG3_SPEAKERS", "1", 1);
    assert(!bg3_speakers_code(meta, 2, code.rw, 0x4000, at)); // something else is there
    memcpy(w + CHECKED / 4, checked, sizeof checked);
    assert(!bg3_speakers_code(meta, 2, code.rw, 0x100 + DONE, at)); // the code ends too soon
    assert(bg3_speakers_code(meta, 2, code.rw, 0x4000, at) && !os_code_seal(&code));
    g_code = at + 0x100;

    g_bg3_moved = (uint64_t)(uintptr_t)g_data - LOCK;
    void *lock = g_data;
    uint8_t *first = g_outputs[0], *main_one = g_outputs[1];
    // No sound engine: 0, and no look at the lock
    pthread_t t = keep(lock);
    assert(ask(0, 0x66) == 0);
    // Taken before there was any answer: the game's own way; so is another device, always
    assert(ask(0, 1) == ASKED && ask(5, 1) == ASKED);
    let_go(t);
    assert(ask(5, 1) == ASKED);
    // Nothing there yet, then an output that isn't ready, then one behind another that isn't the main one
    assert(ask(0, 1) == 0);
    set(g_data, (uint32_t)(OUTPUTS - LOCK), (uint64_t)(uintptr_t)first, 8);
    set(first, NEXT, (uint64_t)(uintptr_t)main_one, 8), set(first, CHANNELS, 0x9999, 4), set(first, OUTPUT, 1, 8);
    set(main_one, MAIN, 1, 1), set(main_one, CHANNELS, 0x3102, 4);
    assert(ask(0, 1) == 0);
    set(main_one, OUTPUT, 1, 8);
    assert(ask(0, 1) == 0x3102);
    // Taken: at once, with the last answer, though it has changed
    t = keep(lock);
    set(main_one, CHANNELS, 0x60f108, 4);
    assert(ask(0, 1) == 0x3102 && ask(0, 1) == 0x3102 && ask(5, 1) == ASKED);
    g_off = 1;
    assert(ask(0, 1) == ASKED);
    let_go(t);
    g_way = 2; // with the times: still the game's own way, and the lock is free afterwards
    for (int i = 0; i < 500; i++) assert(ask(0, 1) == ASKED);
    let_go(keep(lock));
    g_off = 0;
    assert(ask(0, 1) == 0x60f108);
    // Objects instead of channels: the number is in another place
    set(main_one, CHANNELS, 0x302, 4), set(main_one, OWN_CHANNELS, 0xf0000004, 4);
    assert(ask(0, 1) == 0xf0000004); // the highest bit doesn't make it the game's own way
    // The lock is free again after each answer
    t = keep(lock);
    assert(ask(0, 1) == 0xf0000004);
    let_go(t);
    puts("ok");
}
