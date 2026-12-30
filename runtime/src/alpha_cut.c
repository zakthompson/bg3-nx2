// Grass and flowers are cut out of their triangles by the alpha of their texture. Only the shader of the pass that draws depth does that;
// the one of the picture relies on the depth and doesn't look at the alpha, though it reads the same texture: the one that is used as a colour. For plants to do without the
// first pass (depth_pass.c), their picture shader gets a twin that looks: the alpha is kept in a variable where the texture is read, and
// tested at the end, so that nothing else in the shader changes.
#include "alpha_cut.h"
#include "spv_ops.h"
#include <stdlib.h>
#include <string.h>

#define EACH(at) for (uint32_t at = 5; at < n; at += w[at] >> 16)
#define OP(at) (w[at] & 0xffff)

uint32_t *bg3_alpha_defs(const uint32_t *w, uint32_t n) {
    if (n < 6 || w[0] != 0x7230203 || w[3] >= 1 << 20) return NULL;
    uint32_t *def = calloc(w[3] + 1, 4);
    if (!def) return NULL;
    EACH(at) {
        if (!(w[at] >> 16) || at + (w[at] >> 16) > n) { free(def); return NULL; }
        const uint32_t op = OP(at), type = op == TYPE_BOOL || op == TYPE_FLOAT || op == POINTER || op == LABEL;
        if (!type && op != EXT && op != CONSTANT && op != VARIABLE && op != LOAD && op != CHAIN && op != EXTRACT && op != SAMPLED && op != SAMPLE && op != SAMPLE_LOD && op != SELECT &&
            !(op >= 126 && op <= 148) && !(op >= 180 && op <= 191) && op != 245) continue;
        if (w[at] >> 16 < (type ? 2 : 3)) { free(def); return NULL; }
        const uint32_t id = w[at + (type ? 1 : 2)];
        if (id < w[3]) def[id] = at;
    }
    return def;
}
static const uint32_t *made(const uint32_t *w, const uint32_t *def, uint32_t bound, uint32_t id, uint32_t op, uint32_t words) {
    const uint32_t at = id < bound ? def[id] : 0;
    return at && OP(at) == op && w[at] >> 16 >= words ? w + at : NULL;
}
static int constant(const uint32_t *w, const uint32_t *def, uint32_t bound, uint32_t id, float v) {
    const uint32_t *c = made(w, def, bound, id, CONSTANT, 4);
    return c && !memcmp(c + 3, &v, 4);
}
const uint32_t *bg3_alpha_branch(const uint32_t *w, uint32_t n, uint32_t to) {
    const uint32_t *from = NULL;
    EACH(at) {
        if (OP(at) == SWITCH) return NULL;
        if (OP(at) == BRANCH && w[at + 1] == to) return NULL;
        if (OP(at) != BRANCH_IF) continue;
        if (w[at + 3] == to || (w[at + 2] == to && from)) return NULL;
        if (w[at + 2] == to) from = w + at;
    }
    return from;
}
int bg3_alpha_fades(const uint32_t *w, uint32_t n, const uint32_t *def, uint32_t bound, uint32_t killed) { // step(dots, how much) - 0.5 < 0
    const uint32_t *stop = bg3_alpha_branch(w, n, killed), *less = stop ? made(w, def, bound, stop[1], LESS, 5) : NULL;
    const uint32_t *sub = less && constant(w, def, bound, less[4], 0) ? made(w, def, bound, less[3], SUB, 5) : NULL;
    const uint32_t *step = sub && constant(w, def, bound, sub[4], 0.5f) ? made(w, def, bound, sub[3], EXT, 7) : NULL;
    return step && step[4] == STEP;
}
static uint32_t binding_of(const uint32_t *w, uint32_t n, const uint32_t *def, uint32_t bound, const uint32_t *sample) { // of set 1; 0: another
    const uint32_t *both = sample ? made(w, def, bound, sample[3], SAMPLED, 5) : NULL, *load = both ? made(w, def, bound, both[3], LOAD, 4) : NULL;
    uint32_t set = ~0u, binding = 0;
    if (!load || !made(w, def, bound, load[3], VARIABLE, 4)) return 0;
    EACH(at) if (OP(at) == DECORATE && w[at] >> 16 == 4 && w[at + 1] == load[3]) { if (w[at + 2] == 34) set = w[at + 3]; if (w[at + 2] == 33) binding = w[at + 3]; }
    return set == 1 ? binding : 0;
}
uint32_t bg3_alpha_binding(const uint32_t *w, uint32_t n, const uint32_t *def, uint32_t bound, uint32_t id) {
    const uint32_t *alpha = made(w, def, bound, id, EXTRACT, 5), *pick = alpha && alpha[4] == 3 ? made(w, def, bound, alpha[3], SELECT, 6) : NULL;
    if (!alpha || alpha[4] != 3) return 0;
    const uint32_t from = pick ? pick[5] : alpha[3]; // a constant instead of a tile that isn't there
    const uint32_t *sample = made(w, def, bound, from, SAMPLE, 5);
    return binding_of(w, n, def, bound, sample ? sample : made(w, def, bound, from, SAMPLE_LOD, 5));
}

// What is used instead of this sample if the tile of the texture isn't there; or the sample itself. from: where that is made
static uint32_t picked(const uint32_t *w, uint32_t n, uint32_t sample, uint32_t *from) {
    EACH(at) if (OP(at) == SELECT && w[at] >> 16 == 6 && w[at + 5] == sample) return *from = at, w[at + 2];
    return sample;
}
static int colour_of(const uint32_t *w, uint32_t n, uint32_t id) { // whether its first three parts are taken as they are; a normal map's aren't
    EACH(at) if (OP(at) == SHUFFLE && w[at] >> 16 == 8 && w[at + 3] == id && w[at + 5] == 0 && w[at + 6] == 1 && w[at + 7] == 2) return 1;
    return 0;
}

uint32_t *bg3_alpha_twin(const uint32_t *w, uint32_t n, float limit, uint32_t *n_out, uint32_t *binding) {
    uint32_t *def = bg3_alpha_defs(w, n), *out = NULL;
    if (!def) return NULL;
    const uint32_t bound = w[3];
    const float one = 1;
    uint32_t below;
    memcpy(&below, &limit, 4);
    uint32_t killed = 0, kills = 0, returns = 0, ends = 0, others = 0, label = 0, first = 0, boolean = 0, number = 0, pointer = 0, c_one = 0, texture = 0, read = 0, colour = 0;
    EACH(at) {
        const uint32_t op = OP(at);
        if (op == LABEL) label = w[at + 1], first = first ? first : at;
        if (op == KILL) killed = label, kills++;
        returns += op == RETURN, ends += op == FUNCTION_END, others += op == DEMOTE || op == TERMINATE || op == SWITCH || op == 254;
        others += op == EXECUTION_MODE && w[at + 2] == 9; // tests the depth before the shader runs: what it cuts away would be written too
        if (op == TYPE_BOOL) boolean = w[at + 1];
        if (op == TYPE_FLOAT && w[at + 2] == 32) number = w[at + 1];
        if (op == POINTER && w[at + 2] == 7 && number && w[at + 3] == number) pointer = w[at + 1];
        if (op == CONSTANT && w[at + 1] == number && !memcmp(w + at + 3, &one, 4)) c_one = w[at + 2];
        if ((op == SAMPLE || op == SAMPLE_LOD) && w[at] >> 16 >= 5) {
            uint32_t from = at;
            const uint32_t b = binding_of(w, n, def, bound, w + at), id = picked(w, n, w[at + 2], &from);
            if (b && !colour && colour_of(w, n, id)) texture = b, read = from, colour = id;
        }
    }
    if (kills == 1 && returns == 1 && ends == 1 && !others && first && boolean && pointer && c_one && colour &&
        bg3_alpha_fades(w, n, def, bound, killed) && (out = malloc((n + 40) * 4))) {
        const uint32_t kept = bound, alpha = bound + 1, now = bound + 2, low = bound + 3, gone = bound + 4, stays = bound + 5, c_limit = bound + 6;
        uint32_t to = 5;
        memcpy(out, w, 20), out[3] = bound + 7;
#define PUT(...) do { const uint32_t put[] = {__VA_ARGS__}; memcpy(out + to, put, sizeof put), out[to] |= (uint32_t)(sizeof put / 4) << 16, to += sizeof put / 4; } while (0)
        EACH(at) {
            if (OP(at) == FUNCTION) PUT(CONSTANT, number, c_limit, below); // the only one
            if (OP(at) == RETURN) {
                PUT(LOAD, number, now, kept);
                PUT(LESS, boolean, low, now, c_limit);
                PUT(SELECTION, stays, 0);
                PUT(BRANCH_IF, low, gone, stays);
                PUT(LABEL, gone);
                PUT(KILL);
                PUT(LABEL, stays);
            }
            memcpy(out + to, w + at, (w[at] >> 16) * 4), to += w[at] >> 16;
            if (at == first) PUT(VARIABLE, pointer, kept, 7, c_one);
            if (at == read) { PUT(EXTRACT, number, alpha, colour, 3); PUT(STORE, kept, alpha); }
        }
        *n_out = to, *binding = texture;
    }
    free(def);
    return out;
}
