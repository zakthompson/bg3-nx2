// The game draws the world twice: first its depth only, then the picture (the G-buffer), where only what lies exactly at that depth is
// worked out. Both passes draw the same triangles, 2.25 million each in Act 3's heavy frames, and that is most of their 5 ms each. Nothing
// reads the depth between the two (a recorded frame). A thing can do without the first pass if the second one tests and writes its
// depth itself, and that changes nothing in the picture if the second pass's shader cuts the holes that the first one's does.
// The second pass is drawn by other threads at the same time, so what it does with a model is taken from the frame before.
//   BG3_DEPTH_LOG=1   how many triangles there are of each kind
#include "depth_pass.h"
#include <stdio.h>
#include <stdlib.h>

enum { PIPES = 1 << 15, MODELS = 1 << 13, NEAR = 16 };
static uint64_t g_pipe[PIPES];                        // the handle, with the kind in place of its top 4 bits
static struct { uint64_t model; uint32_t now, before; } g_model[MODELS]; // in which frame, << 8, and the kinds that were drawn there, a bit for each
static uint32_t g_frame = 1;
static uint64_t g_count[3][8];                        // triangles: by kind in the first pass, and what the second one had for the model; 0: nothing, 7: several kinds
static uint32_t mix(uint64_t h) { return (uint32_t)((h ^ h >> 33) * 0xff51afd7ed558ccdull >> 40); }
#define HANDLE(h) ((h) & ~0ull >> 4)

void bg3_depth_pipeline(uint64_t p, int kind) {
    if (!p) return;
    for (uint32_t i = 0, at = mix(HANDLE(p)); i < NEAR; i++) {
        uint64_t *s = &g_pipe[(at + i) % PIPES], v = __atomic_load_n(s, __ATOMIC_RELAXED);
        while (!v || HANDLE(v) == HANDLE(p)) {
            if (!v && kind == DEPTH_NONE) return;
            if (__atomic_compare_exchange_n(s, &v, HANDLE(p) | (uint64_t)kind << 60, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) return;
        }
    }
}
int bg3_depth_kind(uint64_t p) {
    for (uint32_t i = 0, at = mix(HANDLE(p)); i < NEAR; i++) {
        const uint64_t v = __atomic_load_n(&g_pipe[(at + i) % PIPES], __ATOMIC_ACQUIRE);
        if (!v) break;
        if (HANDLE(v) == HANDLE(p)) return (int)(v >> 60);
    }
    return DEPTH_NONE;
}
static int logging(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("BG3_DEPTH_LOG"); on = e && atoi(e) > 0; }
    return on;
}
// The kinds that the second pass had for this model in the last frame, a bit for each; 0: not known
static uint32_t kinds_before(uint64_t model, uint32_t frame) {
    for (uint32_t i = 0, at = mix(model); i < NEAR; i++) {
        const uint64_t m = __atomic_load_n(&g_model[(at + i) % MODELS].model, __ATOMIC_ACQUIRE);
        if (!m) break;
        if (m != model) continue;
        const uint32_t now = __atomic_load_n(&g_model[(at + i) % MODELS].now, __ATOMIC_RELAXED), before = __atomic_load_n(&g_model[(at + i) % MODELS].before, __ATOMIC_RELAXED);
        return (now >> 8 == frame - 1 ? now : before >> 8 == frame - 1 ? before : 0) & 255;
    }
    return 0;
}
static void drawn(uint64_t model, int kind, uint32_t frame) {
    for (uint32_t i = 0, at = mix(model); i < NEAR; i++) {
        uint64_t m = __atomic_load_n(&g_model[(at + i) % MODELS].model, __ATOMIC_ACQUIRE);
        if (!m && __atomic_compare_exchange_n(&g_model[(at + i) % MODELS].model, &m, model, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) m = model;
        if (m != model) continue;
        uint32_t *now = &g_model[(at + i) % MODELS].now, v = __atomic_load_n(now, __ATOMIC_RELAXED), next;
        do next = v >> 8 == frame ? v | 1u << kind : frame << 8 | 1u << kind;
        while (v != next && !__atomic_compare_exchange_n(now, &v, next, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
        if (v >> 8 != frame) __atomic_store_n(&g_model[(at + i) % MODELS].before, v, __ATOMIC_RELAXED);
        return;
    }
}
int bg3_depth_draw(uint64_t model, int kind, uint32_t triangles) {
    const uint32_t frame = __atomic_load_n(&g_frame, __ATOMIC_RELAXED) & 0xffffff;
    if (kind >= PICTURE_EQUAL) {
        if (model) drawn(model, kind, frame);
        if (logging()) __atomic_fetch_add(&g_count[0][kind], triangles, __ATOMIC_RELAXED);
        return 0;
    }
    if (kind == DEPTH_NONE) return 0;
    const uint32_t kinds = model ? kinds_before(model, frame) : 0;
    if (logging()) {
        const int what = !kinds ? 0 : kinds & (kinds - 1) ? 7 : __builtin_ctz(kinds);
        __atomic_fetch_add(&g_count[kind][what], triangles, __ATOMIC_RELAXED);
    }
    return kinds && !(kinds & ~(1u << PICTURE_HOLES | (kind == DEPTH_SOLID ? 1u << PICTURE_SOLID : 0)));
}
void bg3_depth_frame(void) {
    const uint32_t frame = __atomic_add_fetch(&g_frame, 1, __ATOMIC_RELAXED);
    if (!logging() || frame % 300) return;
    for (int k = DEPTH_SOLID; k <= DEPTH_HOLES; k++) {
        const uint64_t *c = g_count[k];
        fprintf(stderr, "[depth] %s: k triangles per frame by what the picture has for the model: needs the depth %llu, draws it %llu, draws it with holes %llu, several %llu, not known %llu\n",
                k == DEPTH_HOLES ? "with holes" : "solid", (unsigned long long)c[PICTURE_EQUAL] / 300000, (unsigned long long)c[PICTURE_SOLID] / 300000,
                (unsigned long long)c[PICTURE_HOLES] / 300000, (unsigned long long)c[7] / 300000, (unsigned long long)c[0] / 300000);
    }
    for (int k = 0; k < 3; k++) for (int i = 0; i < 8; i++) __atomic_store_n(&g_count[k][i], 0, __ATOMIC_RELAXED);
}
