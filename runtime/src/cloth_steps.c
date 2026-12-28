// Clothes and hair that hang freely are simulated piece by piece, each by one job, and GameThread waits until the last one is done. In the end
// battle about four pieces move per frame; they wait for 0.02 ms, take 0.94 ms on average and the longest 1.9, which is how long GameThread
// waits (log 272). Half of a piece's time is the simulation, by the library NvCloth. That divides the time that has passed into steps, as many as
// time times a number the game sets for the cloth: 30 per second, by what was counted. So a piece that is moved in every fourth frame
// (BG3_CLOTH_RATE) makes four steps at once, and one that is moved in every frame, held at 30, makes one and never changes here.
//
//   BG3_CLOTH_STEPS=<n>  a piece makes no more than n steps at a time, longer ones instead. With BG3_AB=steps:<seconds> in turns with the
//                        library's own way. A large number changes nothing and only counts how many are made.
//
// The time that passes stays the same: the library works out a step's length from their number behind this place. Longer steps make cloth
// a little softer and may let it through a body that moves fast.
#include "cloth_steps.h"
#include "vk_ab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, AT = 0x50, KINDS = 32, NO_LIMIT = 1 << 20 };
static const uint64_t STEPS = 0x1458d9870; // nv::cloth::IterationStateFactory (rdi: itself, rsi: the cloth, xmm0: the time)
static const uint32_t is[4] = {0x7100081f /* cmp w0, #2 */, 0x1a8da00d /* csel w13, w0, w13, ge; w13 is 1 */, 0x1e2201a3 /* scvtf s3, w13 */, 0xb90000ed /* str w13, [x7] */};
uint64_t bg3_cloth_steps_go_on;
uint32_t bg3_cloth_steps_most = NO_LIMIT, bg3_cloth_steps_made, bg3_cloth_steps_wanted[KINDS]; // the limit just now; steps made; how often so many were wanted, the last: or more
static uint32_t g_most;
extern char bg3_cloth_steps_hook[];

#ifdef __APPLE__
#define SYM(s) "_" s
#define AT_(s) "adrp x16, _" s "@PAGE\n add x16, x16, _" s "@PAGEOFF\n"
#else
#define SYM(s) s
#define AT_(s) "adrp x16, " s "\n add x16, x16, :lo12:" s "\n"
#endif
// x16, x17, x22 and x23 are the translator's own and free here.
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_cloth_steps_hook") "\n" SYM("bg3_cloth_steps_hook") ":\n"
        "cmp w0, #2\n csel w13, w0, w13, ge\n"
        "mov w17, #31\n cmp w13, w17\n csel w17, w13, w17, lo\n"
        AT_("bg3_cloth_steps_wanted") "add x16, x16, w17, uxtw #2\n mov w22, #1\n stadd w22, [x16]\n"
        AT_("bg3_cloth_steps_most") "ldr w17, [x16]\n cmp w13, w17\n csel w13, w13, w17, lo\n"
        AT_("bg3_cloth_steps_made") "stadd w13, [x16]\n"
        "scvtf s3, w13\n str w13, [x7]\n" AT_("bg3_cloth_steps_go_on") "ldr x16, [x16]\n br x16\n");

int bg3_cloth_steps_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at) {
    const char *e = getenv("BG3_CLOTH_STEPS");
    const int most = e ? atoi(e) : 0;
    if (most < 1) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != STEPS) i++;
    if (i == fns || (uint64_t)f[i].off + AT + 16 > code_size || memcmp(code + f[i].off + AT, is, 16)) {
        fprintf(stderr, "[steps] the clothes' simulation isn't what was expected; it stays as it was\n");
        return 0;
    }
    uint8_t *const at = code + f[i].off + AT;
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t to = (uint64_t)(uintptr_t)bg3_cloth_steps_hook;
    bg3_cloth_steps_go_on = runs_at + f[i].off + AT + 16;
    memcpy(at, jump, 8), memcpy(at + 8, &to, 8);
    g_most = bg3_cloth_steps_most = most < NO_LIMIT ? (uint32_t)most : NO_LIMIT;
    fprintf(stderr, "[steps] a piece of cloth makes up to %u steps at a time\n", g_most);
    return 1;
}
void bg3_cloth_steps_frame(void) {
    static uint32_t frame;
    if (!g_most) return;
    __atomic_store_n(&bg3_cloth_steps_most, bg3_ab_off("steps") ? NO_LIMIT : g_most, __ATOMIC_RELAXED);
    if (++frame % 600) return;
    char line[400];
    uint32_t pieces = 0, wanted = 0;
    int n = 0;
    for (uint32_t k = 0; k < KINDS; k++) {
        const uint32_t many = __atomic_exchange_n(&bg3_cloth_steps_wanted[k], 0, __ATOMIC_RELAXED);
        pieces += many, wanted += many * k;
        if (many && n < (int)sizeof line - 24) n += snprintf(line + n, sizeof line - (size_t)n, " %u%s:%u", k, k == KINDS - 1 ? "+" : "", many);
    }
    line[n] = 0;
    fprintf(stderr, "[steps] 600 frames: %u pieces, %u steps instead of %u; pieces by steps wanted:%s\n", pieces, __atomic_exchange_n(&bg3_cloth_steps_made, 0, __ATOMIC_RELAXED), wanted, line);
}
