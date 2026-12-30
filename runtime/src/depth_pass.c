// The game draws the world twice: first its depth only, then the picture (the G-buffer), where only what lies exactly at that depth is
// worked out. Both passes draw the same triangles, 2.25 million each in Act 3's heavy frames, and that is most of their 5 ms each. Nothing
// reads the depth between the two (a recorded frame). A thing can do without the first pass if the second one tests and writes its
// depth itself. That changes nothing in the picture as long as the first pass's shader cuts no holes, which the second one's doesn't do.
//
// Most of the depth shaders can cut holes, but nearly all of those only where something stands between the camera and the character, and
// only if a value of the material is 1. bg3_depth_shader() finds these by what they are made of, and the value is read at every draw.
//
// The second pass's pipelines get a depth state that can be changed while drawing (VK_EXT_extended_dynamic_state). Other threads record it
// at the same time as the first pass, so whether a model does without the first is decided by what the two did with it in the frame before.
// If they should ever disagree, then in the first frame in which the holes of a model are cut they are still filled.
// Plants are the other kind: the alpha of their texture cuts them out. Their picture's pipelines get a twin that cuts too (alpha_cut.c), and it
// is used where the first pass has left the model out.
//   BG3_NO_ZPRE=3        this; 1 and 2: older ways, to measure (vk_bridge.c)
//   BG3_DEPTH_LEAST=<n>  only draws of so many triangles or more are left out
//   BG3_DEPTH_LOG=1      how many triangles there are of each kind
//   BG3_PLANTS_ONCE=0    not for plants
//                        BG3_AB=depth:<s>, grass:<s> takes turns
#include "depth_pass.h"
#include "vk_ab.h"
#include "spv_ops.h"
#include "vk_index.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BOXES = 1 << 15, PIPES = 1 << 15, MODELS = 1 << 14, SETS = 1 << 15, SHADERS = 1 << 14, NEAR = 32 };
static uint32_t mix(uint64_t h) { return (uint32_t)((h ^ h >> 33) * 0xff51afd7ed558ccdull >> 40); }

// ---- Handles and what is known about them. Drivers use the handles of destroyed things again, so everything is told at every creation.
typedef struct { uint64_t key; uint32_t what; } Known;
static Known g_pipe[PIPES], g_shader[SHADERS];
static void learn(Known *t, uint32_t size, uint64_t key, uint32_t what) {
    for (uint32_t i = 0, at = mix(key); key && i < NEAR; i++) {
        Known *k = &t[(at + i) % size];
        uint64_t v = __atomic_load_n(&k->key, __ATOMIC_ACQUIRE);
        if (!v && !what) return; // what isn't found is 0
        if (!v && __atomic_compare_exchange_n(&k->key, &v, key, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) v = key;
        if (v == key) { __atomic_store_n(&k->what, what, __ATOMIC_RELEASE); return; }
    }
}
static uint32_t known(const Known *t, uint32_t size, uint64_t key) {
    for (uint32_t i = 0, at = mix(key); i < NEAR; i++) {
        const uint64_t v = __atomic_load_n(&t[(at + i) % size].key, __ATOMIC_ACQUIRE);
        if (v == key) return __atomic_load_n(&t[(at + i) % size].what, __ATOMIC_ACQUIRE);
        if (!v) break;
    }
    return 0;
}
void bg3_depth_pipeline(uint64_t p, uint32_t what) { learn(g_pipe, PIPES, p, what); }
uint32_t bg3_depth_about(uint64_t p) { return known(g_pipe, PIPES, p); }

// ---- The shaders. what: DEPTH_CUT, and in the upper bits where the value is: binding << 8, offset << 16; for plants also the texture's binding << 28
typedef struct { const uint32_t *w; uint32_t n, bound, *def; } Code;
static const uint32_t *def(const Code *c, uint32_t id, uint32_t op) { // what makes this id, if it is this instruction
    const uint32_t at = id < c->bound ? c->def[id] : 0;
    return at && (c->w[at] & 0xffff) == op ? c->w + at : NULL;
}
static int is_float(const Code *c, uint32_t id, float *v) {
    const uint32_t *k = def(c, id, 43);
    if (k) memcpy(v, k + 3, 4);
    return k != NULL;
}
static uint32_t switch_of(const Code *c, uint32_t x) { // x is 1 unless a value of the material is 1: where that value is
    const uint32_t *phi = def(c, x, PHI);
    float one[2] = {0, 0};
    if (!phi || *phi >> 16 != 7) return 0;
    int way = -1;
    for (int i = 0; i < 2; i++) if (is_float(c, phi[3 + i * 2], &one[i]) && one[i] == 1) way = i;
    if (way < 0) return 0;
    const uint32_t from = phi[4 + way * 2], *start = def(c, from, LABEL);
    if (!start || (start[2] & 0xffff) != BRANCH) return 0; // nothing happens on that way
    const uint32_t *fork = NULL;
    for (uint32_t at = 5; at < c->n; at += c->w[at] >> 16) {
        const uint32_t *w = c->w + at;
        if ((*w & 0xffff) == BRANCH && w[1] == from) return 0;
        if ((*w & 0xffff) == BRANCH_IF && (w[2] == from || w[3] == from)) { if (fork || w[2] == from) return 0; fork = w; }
    }
    // That is the way if a value of the material isn't 1
    const uint32_t *equal = fork ? def(c, fork[1], EQUAL) : NULL, *load = equal ? def(c, equal[3], LOAD) : NULL, *chain = load ? def(c, load[3], CHAIN) : NULL;
    const uint32_t *of = chain && *chain >> 16 == 5 ? def(c, chain[3], VARIABLE) : NULL, *member = of ? def(c, chain[4], 43) : NULL, *pointer = of ? def(c, of[1], POINTER) : NULL;
    if (!member || !pointer || of[3] != 2 || !is_float(c, equal[4], &one[0]) || one[0] != 1) return 0;
    uint32_t set = ~0u, binding = ~0u, offset = ~0u;
    for (uint32_t at = 5; at < c->n; at += c->w[at] >> 16) {
        const uint32_t *w = c->w + at;
        if ((*w & 0xffff) == DECORATE && w[1] == of[2] && *w >> 16 == 4) { if (w[2] == 34) set = w[3]; if (w[2] == 33) binding = w[3]; }
        if ((*w & 0xffff) == MEMBER && *w >> 16 == 5 && w[1] == pointer[3] && w[2] == member[3] && w[3] == 35) offset = w[4];
    }
    return set == 1 && binding < DEPTH_BINDINGS && offset < 1 << 12 && !(offset & 3) ? DEPTH_CUT | binding << 8 | offset << 16 : 0;
}
static uint32_t cut_only(const Code *c) {
    uint32_t label = 0, killed = 0, kills = 0, functions = 0, others = 0;
    for (uint32_t at = 5; at < c->n; at += c->w[at] >> 16) {
        const uint32_t op = c->w[at] & 0xffff;
        if (op == LABEL) label = c->w[at + 1];
        if (op == KILL) killed = label, kills++;
        functions += op == 54, others += op == 238 || op == 4416 || op == 251; // demote, terminate, switch
    }
    if (kills != 1 || functions != 1 || others) return 0;
    const uint32_t *stop = NULL;
    for (uint32_t at = 5; at < c->n; at += c->w[at] >> 16) {
        const uint32_t *w = c->w + at;
        if ((*w & 0xffff) == BRANCH && w[1] == killed) return 0;
        if ((*w & 0xffff) == BRANCH_IF && w[3] == killed) return 0;
        if ((*w & 0xffff) == BRANCH_IF && w[2] == killed) { if (stop) return 0; stop = w; }
    }
    // It stops if x - c < 0, with x from one of two ways here, and by one of them it is 1
    const uint32_t *less = stop ? def(c, stop[1], LESS) : NULL, *sub = less ? def(c, less[3], SUB) : NULL;
    float zero, half = 0;
    if (!less || !is_float(c, less[4], &zero) || (sub && !is_float(c, sub[4], &half)) || !(1 - half >= zero)) return 0;
    return switch_of(c, sub ? sub[3] : less[3]);
}
// Two kills: one if the alpha, times such an x, is below a half, and one that thins it out in the distance, as the picture's shader does too
static uint32_t cut_alpha(const Code *c) {
    uint32_t label = 0, killed[2], kills = 0, functions = 0, others = 0, what = 0;
    for (uint32_t at = 5; at < c->n; at += c->w[at] >> 16) {
        const uint32_t op = c->w[at] & 0xffff;
        if (op == LABEL) label = c->w[at + 1];
        if (op == KILL) { if (kills == 2) return 0; killed[kills++] = label; }
        functions += op == 54, others += op == 5380 || op == 4416 || op == 251;
    }
    if (functions != 1 || others) return 0;
    for (uint32_t i = 0; i < kills; i++) {
        if (bg3_alpha_fades(c->w, c->n, c->def, c->bound, killed[i])) continue;
        const uint32_t *stop = bg3_alpha_branch(c->w, c->n, killed[i]), *less = stop ? def(c, stop[1], LESS) : NULL, *sub = less ? def(c, less[3], SUB) : NULL, *fma = less ? def(c, less[3], EXT) : NULL;
        float zero, half;
        if (what || !less || !is_float(c, less[4], &zero) || zero != 0) return 0;
        uint32_t alpha = 0, x = 0, limit = 0;
        if (sub && is_float(c, sub[4], &half)) alpha = sub[3];
        if (fma && *fma >> 16 == 8 && fma[4] == FMA && is_float(c, fma[7], &half)) alpha = fma[5], x = fma[6], half = -half;
        while (limit < ALPHA_LIMITS && alpha && half != g_alpha_limit[limit]) limit++;
        const uint32_t binding = alpha ? bg3_alpha_binding(c->w, c->n, c->def, c->bound, alpha) : 0, at = x ? switch_of(c, x) : 0;
        if (!binding || binding >= DEPTH_BINDINGS || (x && !at) || limit == ALPHA_LIMITS) return 0;
        what = (DEPTH_ALPHA + limit) | binding << 28 | (x ? at & ~255u : 255u << 8);
    }
    return what;
}
void bg3_depth_shader(uint64_t module, const uint32_t *w, uint32_t n) {
    uint32_t what = DEPTH_SOLID;
    Code c = {w, n, n > 5 ? w[3] : 0, NULL};
    for (uint32_t at = 5; at < n; at += w[at] >> 16) {
        if (!(w[at] >> 16) || at + (w[at] >> 16) > n) { what = DEPTH_HOLES; break; }
        if ((w[at] & 0xffff) == 252 || (w[at] & 0xffff) == 238 || (w[at] & 0xffff) == 4416) what = DEPTH_CUT;
    }
    if (what == DEPTH_CUT) {
        what = DEPTH_HOLES;
        if ((c.def = bg3_alpha_defs(w, n))) {
            const uint32_t cut = cut_only(&c), alpha = cut ? 0 : cut_alpha(&c);
            if (cut || alpha) what = cut ? cut : alpha;
            free(c.def);
        }
    }
    learn(g_shader, SHADERS, module, what);
}
uint32_t bg3_depth_shader_about(uint64_t module) { const uint32_t v = known(g_shader, SHADERS, module); return v ? v : DEPTH_HOLES; }

// ---- The materials' constants: which buffers a set has, and where in them the one in use now is
typedef struct { uint64_t set, buffer[DEPTH_BINDINGS], at[DEPTH_BINDINGS], view[DEPTH_BINDINGS]; uint32_t dynamic; } Set; // dynamic: a bit for each binding whose place comes when the set is bound
static Set g_set[SETS];
static Set *set_of(uint64_t set, int make) {
    for (uint32_t i = 0, at = mix(set); set && i < NEAR; i++) {
        Set *s = &g_set[(at + i) % SETS];
        uint64_t v = __atomic_load_n(&s->set, __ATOMIC_ACQUIRE);
        if (!v && !make) return NULL;
        if (!v && __atomic_compare_exchange_n(&s->set, &v, set, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) v = set;
        if (v == set) return s;
    }
    return NULL;
}
void bg3_depth_write_set(uint64_t set, uint32_t binding, uint32_t element, VkDescriptorType type, uint64_t buffer, uint64_t at) {
    const int moving = type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC || type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
    if (!moving && type != VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) return;
    Set *s = set_of(set, 1);
    if (!s) return;
    if (binding >= DEPTH_BINDINGS || element) { if (moving) __atomic_fetch_or(&s->dynamic, binding < 31 && !element ? 1u << binding : 1u << 31, __ATOMIC_RELAXED); return; }
    s->buffer[binding] = buffer, s->at[binding] = at;
    if (moving) __atomic_fetch_or(&s->dynamic, 1u << binding, __ATOMIC_RELEASE);
    else __atomic_fetch_and(&s->dynamic, ~(1u << binding), __ATOMIC_RELEASE);
}
void bg3_depth_write_image(uint64_t set, uint32_t binding, uint64_t view) {
    Set *s = binding < DEPTH_BINDINGS ? set_of(set, 1) : NULL;
    if (s) __atomic_store_n(&s->view[binding], view, __ATOMIC_RELAXED);
}
uint64_t bg3_depth_texture(const DepthState *d, uint32_t about) {
    const Set *s = (about & 255) >= DEPTH_ALPHA && d->bound[1].set ? set_of(d->bound[1].set, 0) : NULL;
    return s ? __atomic_load_n(&s->view[about >> 28 & (DEPTH_BINDINGS - 1)], __ATOMIC_RELAXED) : 0;
}
void bg3_depth_new_set(uint64_t set) { // an old one may have had the same handle
    Set *s = set_of(set, 0);
    if (s) memset(s->buffer, 0, sizeof s->buffer), memset(s->view, 0, sizeof s->view), __atomic_store_n(&s->dynamic, 0, __ATOMIC_RELEASE);
}
void bg3_depth_bind(DepthState *d, uint32_t first, uint32_t n, const VkDescriptorSet *sets, uint32_t offsets_n, const uint32_t *offsets) {
    for (uint32_t i = first; i < 2 && i < first + n; i++) {
        d->bound[i].set = n == 1 && offsets_n <= DEPTH_BINDINGS ? (uint64_t)(uintptr_t)sets[0] : 0; // the game binds each by itself
        d->bound[i].offsets = offsets_n;
        for (uint32_t k = 0; d->bound[i].set && k < offsets_n; k++) d->bound[i].offset[k] = offsets[k];
        if (!i) d->lines = 0;
    }
}
// Constants that a draw gets now: from one of its first two sets
static int constants(const DepthState *d, int set, uint32_t binding, uint32_t from, void *to, uint32_t bytes) {
    const Set *s = d->bound[set].set ? set_of(d->bound[set].set, 0) : NULL;
    if (!s || !s->buffer[binding]) return 0;
    const uint32_t dynamic = __atomic_load_n(&s->dynamic, __ATOMIC_ACQUIRE);
    uint64_t at = s->at[binding] + from, size = 0;
    if (dynamic >> 31 || (uint32_t)__builtin_popcount(dynamic) != d->bound[set].offsets) return 0;
    if (dynamic >> binding & 1) at += d->bound[set].offset[__builtin_popcount(dynamic & ((1u << binding) - 1))];
    const uint8_t *start = bg3_vk_index_bytes(s->buffer[binding], &size);
    if (!start || at + bytes > size) return 0;
    memcpy(to, start + at, bytes);
    return 1;
}
static uint64_t g_strange;
int bg3_depth_plants(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("BG3_PLANTS_ONCE"); on = !e || atoi(e); }
    return on;
}
int bg3_depth_kind(const DepthState *d, uint32_t about) {
    const int kind = about & 255, alpha = kind >= DEPTH_ALPHA && kind < PICTURE_CUTS;
    if (alpha && (!bg3_depth_plants() || bg3_ab_off("grass"))) return DEPTH_HOLES;
    if ((kind != DEPTH_CUT && !alpha) || (about >> 8 & 255) == 255) return kind;
    float v;
    if (!constants(d, 1, about >> 8 & 255, about >> 16 & 4095, &v, 4)) return DEPTH_HOLES;
    if (v != 0 && v != 1) __atomic_fetch_add(&g_strange, 1, __ATOMIC_RELAXED);
    return v == 0 ? (alpha ? kind : DEPTH_SOLID) : v == 1 && !alpha ? DEPTH_CUT : DEPTH_HOLES; // where plants are, isn't known here
}

// ---- What is cut out. All 30 shaders of this kind that the game has do it in the same way: a point goes if it is nearer than half a width,
// give or take half a metre of noise, to one of two lines: from a point p to a and to b. View constants: set 0, binding 6: a at 0, its width
// at 12, b at 16, its width at 28, p at 32; binding 2: the camera at 208.
enum { ROOM = 1 }; // metres more, so that a model is drawn by the first pass again before something is missing of it
static int lines(DepthState *d) {
    if (d->lines) return d->lines == 1;
    float view[11], camera[3];
    d->lines = 2;
    if (!constants(d, 0, 6, 0, view, sizeof view) || !constants(d, 0, 2, 208, camera, sizeof camera)) return 0;
    for (int k = 0; k < 3; k++) d->line[0][k] = view[8 + k] - camera[k], d->line[1][k] = view[k] - camera[k], d->line[2][k] = view[4 + k] - camera[k];
    d->width[0] = view[3], d->width[1] = view[7];
    for (int k = 0; k < 9; k++) if (!(fabsf(d->line[0][k]) < 1e5f)) return 0;
    if (!(d->width[0] >= 0 && d->width[0] < 1e3f && d->width[1] >= 0 && d->width[1] < 1e3f)) return 0;
    d->lines = 1;
    return 1;
}
// Whether the line from p to q goes through the box, or nearer to it than `more`: the corners are counted a bit too near
static int through(const float *p, const float *q, const float *low, const float *high, float more) {
    float from = 0, to = 1;
    for (int k = 0; k < 3; k++) {
        const float l = low[k] - more - p[k], h = high[k] + more - p[k], way = q[k] - p[k];
        if (fabsf(way) < 1e-6f) { if (l > 0 || h < 0) return 0; continue; }
        const float a = l / way, b = h / way;
        from = fmaxf(from, fminf(a, b)), to = fminf(to, fmaxf(a, b));
    }
    return from <= to;
}
static int near_lines(const DepthState *d, const float *low, const float *high, const Placement *at) { // low and high: in the model
    float l[3], h[3];
    for (int i = 0; i < 3; i++) {
        l[i] = h[i] = at->row[i][3];
        for (int k = 0; k < 3; k++) l[i] += fminf(at->row[i][k] * low[k], at->row[i][k] * high[k]), h[i] += fmaxf(at->row[i][k] * low[k], at->row[i][k] * high[k]);
        if (!(l[i] <= h[i])) return 1;
    }
    for (int i = 0; i < 2; i++) if (through(d->line[0], d->line[1 + i], l, h, d->width[i] / 2 + 0.5f + ROOM)) return 1;
    return 0;
}
int bg3_depth_near(DepthState *d, const ModelBox *b, const Placement *at, uint32_t n) {
    if (!lines(d)) return 1;
    for (uint32_t m = 0; m < n; m++) {
        if (!near_lines(d, b->low, b->high, at + m)) continue;
        if (!b->parts) return 1;
        for (int i = 0; i < b->parts; i++) {
            float low[3], high[3];
            for (int k = 0; k < 3; k++) {
                const float size = b->high[k] - b->low[k];
                low[k] = b->low[k] + size * (float)b->part[i][k] / 255, high[k] = b->low[k] + size * (float)b->part[i][3 + k] / 255;
            }
            if (near_lines(d, low, high, at + m)) return 1;
        }
    }
    return 0;
}

// ---- The models
static struct { uint64_t model; int state; ModelBox box; } g_box[BOXES]; // 1: being written, 2: there
// Which model was drawn in which way. The two passes are recorded at the same time by two threads, which note the same models; so nothing that one of them reads is written by the other
// in the same frame: a draw is noted with a store in this frame's half, and only the other half is read. An exchange took 200 to 300 ns
// here, as it lets go of all commands that were written before it first, and as the other core had the line (log 408).
static uint64_t g_known[MODELS];
static struct { uint32_t in[DEPTH_KINDS]; uint64_t texture[2]; } g_drawn[2][MODELS] __attribute__((aligned(64))); // for each kind the frame in which it was last drawn, and with which alpha in the first pass and in the second; [frame & 1]
static uint32_t g_frame = 2; // 0 is "never", so not the frame before the first
static uint64_t g_count[DEPTH_KINDS], g_left; // triangles by kind, and how many were left out
static uint64_t g_looks, g_places, g_full; // draws looked up, places looked at for that, and draws for which no place was left
static int logging(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("BG3_DEPTH_LOG"); on = e && atoi(e) > 0; }
    return on;
}
static uint32_t least(void) {
    static int n = -1;
    if (n < 0) { const char *e = getenv("BG3_DEPTH_LEAST"); n = e ? atoi(e) : 0; }
    return (uint32_t)n;
}
const ModelBox *bg3_depth_box(uint64_t model, const IndexState *s, uint32_t first, uint32_t count, int32_t vertex) {
    if (!model) return NULL;
    for (uint32_t i = 0, at = mix(model); i < NEAR; i++) { // once there it stays: models have numbers that aren't used again
        uint64_t m = __atomic_load_n(&g_box[(at + i) % BOXES].model, __ATOMIC_ACQUIRE);
        if (!m && __atomic_compare_exchange_n(&g_box[(at + i) % BOXES].model, &m, model, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) m = model;
        if (m != model) continue;
        int *state = &g_box[(at + i) % BOXES].state, none = 0;
        ModelBox *box = &g_box[(at + i) % BOXES].box, now;
        if (__atomic_load_n(state, __ATOMIC_ACQUIRE) == 2) return box;
        if (!bg3_vk_index_box(s, first, count, vertex, &now) || !__atomic_compare_exchange_n(state, &none, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return NULL;
        *box = now;
        __atomic_store_n(state, 2, __ATOMIC_RELEASE);
        return box;
    }
    return NULL;
}
static int long_ago(uint32_t at, uint32_t frame) {
    for (int half = 0; half < 2; half++) for (int k = 0; k < DEPTH_KINDS; k++) if (frame - __atomic_load_n(&g_drawn[half][at].in[k], __ATOMIC_RELAXED) <= 600) return 0;
    return 1;
}
// Notes this draw, and tells the kinds of the frame before; 0: not known. same: whether both passes cut by the same texture then
static uint32_t drawn(uint64_t model, int kind, uint64_t texture, uint32_t frame, int *same) {
    const int counts = logging();
    if (counts) __atomic_fetch_add(&g_looks, 1, __ATOMIC_RELAXED);
    for (uint32_t i = 0, from = mix(model); i < NEAR; i++) {
        if (counts) __atomic_fetch_add(&g_places, 1, __ATOMIC_RELAXED);
        const uint32_t at = (from + i) % MODELS;
        uint64_t m = __atomic_load_n(&g_known[at], __ATOMIC_RELAXED);
        if (m != model) {
            if (m && !long_ago(at, frame)) continue;
            if (!__atomic_compare_exchange_n(&g_known[at], &m, model, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED) && m != model) continue;
        }
        if (kind >= DEPTH_ALPHA) __atomic_store_n(&g_drawn[frame & 1][at].texture[kind >= PICTURE_CUTS], texture, __ATOMIC_RELAXED);
        __atomic_store_n(&g_drawn[frame & 1][at].in[kind], frame, __ATOMIC_RELAXED);
        const uint64_t alpha = __atomic_load_n(&g_drawn[~frame & 1][at].texture[0], __ATOMIC_RELAXED);
        *same = alpha && alpha == __atomic_load_n(&g_drawn[~frame & 1][at].texture[1], __ATOMIC_RELAXED);
        const uint32_t *then = g_drawn[~frame & 1][at].in;
        uint32_t kinds = 0;
        for (int k = DEPTH_SOLID; k < DEPTH_KINDS; k++) kinds |= (uint32_t)(__atomic_load_n(&then[k], __ATOMIC_RELAXED) == frame - 1) << k;
        return kinds;
    }
    if (counts) __atomic_fetch_add(&g_full, 1, __ATOMIC_RELAXED);
    return 0;
}
int bg3_depth_draw(uint64_t model, int kind, uint64_t texture, uint32_t triangles, int off) {
    if (kind == DEPTH_NONE) return 0;
    const uint32_t frame = __atomic_load_n(&g_frame, __ATOMIC_RELAXED);
    int same = 0;
    const uint32_t kinds = model ? drawn(model, kind, texture, frame, &same) : 0;
    const uint32_t alpha = kinds >> DEPTH_ALPHA & ((1u << ALPHA_LIMITS) - 1), cuts = kinds >> PICTURE_CUTS & 1, solid = kinds >> DEPTH_SOLID & 1, plain = kinds & (1u << PICTURE_EITHER | 1u << PICTURE_WRITES);
    const int all = !off && !(kinds & (1u << DEPTH_HOLES | 1u << DEPTH_CUT | 1u << PICTURE_EQUAL));
    // Solid in the first pass, and the second can or does write its depth; or cut out in the first, and the second can do the same
    const int without = all && solid && !alpha && (plain || cuts) ? 1 : all && !solid && !plain && cuts && same && alpha && !(alpha & (alpha - 1)) ? 2 + __builtin_ctz(alpha) : 0;
    if (logging()) __atomic_fetch_add(&g_count[kind], triangles, __ATOMIC_RELAXED);
    if (kind >= PICTURE_CUTS) return without;
    if (kind >= PICTURE_EQUAL && kind <= PICTURE_WRITES) return without == 1 && kind == PICTURE_EITHER;
    if (without != (kind == DEPTH_SOLID ? 1 : kind >= DEPTH_ALPHA ? 2 + kind - DEPTH_ALPHA : -1) || triangles < least()) return 0;
    if (logging()) __atomic_fetch_add(&g_left, triangles, __ATOMIC_RELAXED);
    return 1;
}
void bg3_depth_frame(void) {
    const uint32_t frame = __atomic_add_fetch(&g_frame, 1, __ATOMIC_RELAXED);
    if (!logging() || frame % 300) return;
    uint32_t used = 0;
    for (int i = 0; i < MODELS; i++) used += __atomic_load_n(&g_known[i], __ATOMIC_RELAXED) != 0;
    const uint64_t looks = __atomic_exchange_n(&g_looks, 0, __ATOMIC_RELAXED), places = __atomic_exchange_n(&g_places, 0, __ATOMIC_RELAXED);
    fprintf(stderr, "[depth] models: %u of %d places taken; %.0f draws per frame looked up, %.2f places looked at for each; no place left for %.1f per frame\n", used, MODELS, (double)looks / 300,
            looks ? (double)places / (double)looks : 0, (double)__atomic_exchange_n(&g_full, 0, __ATOMIC_RELAXED) / 300);
    uint64_t k[DEPTH_KINDS], alpha = 0, cuts = 0;
    for (int i = 0; i < DEPTH_KINDS; i++) k[i] = __atomic_exchange_n(&g_count[i], 0, __ATOMIC_RELAXED) / 300000;
    for (int i = DEPTH_ALPHA; i < DEPTH_KINDS; i++) *(i < PICTURE_CUTS ? &alpha : &cuts) += k[i];
    fprintf(stderr, "[depth] k triangles per frame: depth only: solid %llu, cut out now %llu, plants %llu, with other holes %llu; left out %llu; picture: needs the depth %llu, either way %llu, plants %llu, writes it %llu; %llu strange values\n",
            (unsigned long long)k[DEPTH_SOLID], (unsigned long long)k[DEPTH_CUT], (unsigned long long)alpha, (unsigned long long)k[DEPTH_HOLES], (unsigned long long)__atomic_exchange_n(&g_left, 0, __ATOMIC_RELAXED) / 300000,
            (unsigned long long)k[PICTURE_EQUAL], (unsigned long long)k[PICTURE_EITHER], (unsigned long long)cuts, (unsigned long long)k[PICTURE_WRITES], (unsigned long long)__atomic_exchange_n(&g_strange, 0, __ATOMIC_RELAXED));
}
