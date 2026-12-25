// The game's pass that puts together its virtual textures reads each layer with a switch over 40 textures, and does so eight
// times for every pixel, plus once with 40 ifs in a row:
//
//     switch (n) { case 0: c = texelFetch(t[0], p); break;  case 1: c = texelFetch(t[1], p); break;  … }
//
// A driver that has no jump tables compares n with every case. As the textures are elements of one array, this is the same:
//
//     if (n < 40) c = texelFetch(t[n], p);
//
// Everything is compared first: the cases must be 0, 1, 2, … and do the same with their element. Else the shader stays as it is.
#include "spv_index.h"
#include <stdlib.h>
#include <string.h>

enum { Extension = 10, ConstantOp = 43, Capability = 17, TypeVoid = 19, TypeForwardPointer = 39, TypeBool = 20, TypeInt = 21, Function = 54,
       Load = 61, AccessChain = 65, Decorate = 71, VectorShuffle = 79, CompositeConstruct = 80, CompositeExtract = 81, SampledImage = 86,
       ImageSampleExplicitLod = 88, ImageFetch = 95, IEqual = 170, ULessThan = 176, Phi = 245, SelectionMerge = 247, Label = 248,
       Branch = 249, BranchConditional = 250, Switch = 251, Unreachable = 255 };
enum { LEAST = 8, MOST = 256, ARRAYS = 8, PLACES = 64, NON_UNIFORM = 5300 };

typedef struct { uint32_t array, index, pointer_type, type; } Element; // what a loaded texture is
typedef struct { uint32_t at, n, words[ARRAYS * 9 + 8]; } Insert;      // before the instruction at `at`
typedef struct {
    const uint32_t *w;
    uint32_t n, bound, *copy, *def; // def: where an id is defined, for the few kinds of instructions that matter; else 0
    uint8_t *dead;                  // words to leave out
    uint32_t bool_type, int_type;
    Insert insert[PLACES];
    uint32_t consts[PLACES * 4], consts_n, marks[PLACES * ARRAYS * 3], marks_n;
    int places;
} S;

static uint32_t op(const S *s, uint32_t at) { return s->w[at] & 0xffff; }
static uint32_t len(const S *s, uint32_t at) { return s->w[at] >> 16; }
static uint32_t defined(const S *s, uint32_t id, uint32_t as) { return id < s->bound && s->def[id] && op(s, s->def[id]) == as ? s->def[id] : 0; }
static int number(const S *s, uint32_t id, uint32_t *value) {
    uint32_t at = defined(s, id, ConstantOp);
    if (at && len(s, at) == 4) *value = s->w[at + 3];
    return at && len(s, at) == 4;
}
static int element(const S *s, uint32_t id, Element *e) {
    uint32_t load = defined(s, id, Load), chain = load ? defined(s, s->w[load + 3], AccessChain) : 0;
    if (!chain || len(s, load) != 4 || len(s, chain) != 5) return 0;
    *e = (Element){.array = s->w[chain + 3], .pointer_type = s->w[chain + 1], .type = s->w[load + 1]};
    return number(s, s->w[chain + 4], &e->index);
}

typedef struct { uint32_t image, result; Element e; } Used; // `result`: the SampledImage made of it, if any
// Compares the block of case k with that of case 0. Fills in the textures used if k is 1.
static int same_block(const S *s, uint32_t first, uint32_t other, uint32_t k, uint32_t *merge, Used *used, int *used_n) {
    uint32_t a = defined(s, first, Label), b = defined(s, other, Label), ours[64], theirs[64];
    int n = 0;
    if (!a || !b) return 0;
    for (a += 2, b += 2;; a += len(s, a), b += len(s, b)) {
        uint32_t o = op(s, a);
        if (s->w[a] != s->w[b] || n == 64) return 0;
        if (o == Branch) break;
        if (o != VectorShuffle && o != CompositeConstruct && o != CompositeExtract && o != SampledImage && o != ImageSampleExplicitLod && o != ImageFetch) return 0;
        for (uint32_t i = 1; i < len(s, a); i++) {
            uint32_t x = s->w[a + i], y = s->w[b + i];
            if (i == 2) continue;
            int known = 0;
            Element ex, ey;
            for (int j = 0; j < n; j++) known |= ours[j] == x && theirs[j] == y;
            if (i == 3 && (o == SampledImage || o == ImageFetch) && !known) {
                if (!element(s, x, &ex) || !element(s, y, &ey) || ex.index != 0 || ey.index != k || ex.array != ey.array || ex.type != ey.type) return 0;
                if (k == 1) {
                    if (*used_n == ARRAYS) return 0;
                    used[(*used_n)++] = (Used){.image = x, .result = o == SampledImage ? s->w[a + 2] : 0, .e = ex};
                }
            } else if (x != y && !known) return 0;
        }
        ours[n] = s->w[a + 2], theirs[n++] = s->w[b + 2];
    }
    if (s->w[a + 1] != s->w[b + 1] || (*merge && *merge != s->w[a + 1])) return 0;
    *merge = s->w[a + 1];
    // What the block hands on must be the same too.
    uint32_t phi = defined(s, *merge, Label);
    if (!phi) return 0;
    for (phi += 2; op(s, phi) == Phi; phi += len(s, phi)) {
        uint32_t x = 0, y = 0;
        for (uint32_t i = 3; i + 1 < len(s, phi); i += 2) {
            if (s->w[phi + i + 1] == first) x = s->w[phi + i];
            if (s->w[phi + i + 1] == other) y = s->w[phi + i];
        }
        int known = x == y;
        for (int j = 0; j < n; j++) known |= ours[j] == x && theirs[j] == y;
        if (!x || !y || !known) return 0;
    }
    return 1;
}
static uint32_t block_end(const S *s, uint32_t at) { // after the last instruction of the block with its label at `at`
    for (;; at += len(s, at))
        if (op(s, at) >= Branch && op(s, at) <= Unreachable) return at + len(s, at);
}
static void drop_block(S *s, uint32_t label) {
    uint32_t at = defined(s, label, Label), end = block_end(s, at);
    memset(s->dead + at, 1, end - at);
}

typedef struct {
    uint32_t selector, merge_at, branch_at, otherwise; // the SelectionMerge and the branch to replace; the block for other numbers
    uint32_t cases[MOST], n;
    uint32_t extra[MOST * 2], extra_n; // further blocks that go
} Choice;

static int read_switch(const S *s, uint32_t merge_at, Choice *c) {
    uint32_t at = merge_at + 3, n = (len(s, at) - 3) / 2;
    if (n < LEAST || n > MOST || len(s, at) != 3 + 2 * n) return 0;
    c->selector = s->w[at + 1], c->otherwise = s->w[at + 2], c->n = n, c->merge_at = merge_at, c->branch_at = at;
    for (uint32_t k = 0; k < n; k++) {
        if (s->w[at + 3 + 2 * k] != k) return 0;
        c->cases[k] = s->w[at + 4 + 2 * k];
    }
    return 1;
}
static int read_ifs(const S *s, uint32_t merge_at, Choice *c) {
    c->merge_at = merge_at, c->branch_at = merge_at + 3;
    for (uint32_t at = merge_at;;) { // the SelectionMerge of one `if`
        uint32_t br = at + 3, equal = defined(s, s->w[br + 1], IEqual), k;
        if (!equal || !number(s, s->w[equal + 4], &k) || k != c->n || (c->n && s->w[equal + 3] != c->selector) || c->n == MOST) break;
        c->selector = s->w[equal + 3];
        c->cases[c->n] = s->w[br + 2];
        if (c->n++) { // the first `if` stays, as the only one
            uint32_t join = defined(s, s->w[at + 1], Label);
            if (!join || op(s, join + 2) != Unreachable) return 0;
            c->extra[c->extra_n++] = s->w[at + 1];
            c->extra[c->extra_n++] = c->otherwise;
        }
        c->otherwise = s->w[br + 3];
        uint32_t next = defined(s, c->otherwise, Label);
        if (!next || op(s, next + 2) != IEqual || op(s, next + 2 + 5) != SelectionMerge || op(s, next + 2 + 5 + 3) != BranchConditional) break;
        at = next + 2 + 5;
    }
    uint32_t last = defined(s, c->otherwise, Label);
    return c->n >= LEAST && last && op(s, last + 2) != Phi;
}

static void replace(S *s, const Choice *c) {
    uint32_t merge = 0;
    Used used[ARRAYS];
    int used_n = 0;
    if (s->places == PLACES || !s->bool_type || !s->int_type) return;
    for (uint32_t k = 1; k < c->n; k++)
        if (!same_block(s, c->cases[0], c->cases[k], k, &merge, used, &used_n)) return;
    if (!used_n) return;

    Insert *in = &s->insert[s->places++];
    uint32_t *w = in->words, limit = s->bound++, below = s->bound++;
    in->at = c->merge_at;
    uint32_t *k = s->consts + s->consts_n;
    k[0] = 4u << 16 | ConstantOp, k[1] = s->int_type, k[2] = limit, k[3] = c->n, s->consts_n += 4;
    for (int i = 0; i < used_n; i++) {
        uint32_t chain = s->bound++, image = s->bound++;
        const uint32_t add[] = {5u << 16 | AccessChain, used[i].e.pointer_type, chain, used[i].e.array, c->selector,
                                4u << 16 | Load, used[i].e.type, image, chain};
        memcpy(w + in->n, add, sizeof add), in->n += 9;
        const uint32_t marks[] = {chain, image, used[i].result};
        for (int m = 0; m < 3; m++)
            if (marks[m]) s->marks[s->marks_n++] = marks[m];
        // The block of case 0 becomes that of all cases.
        uint32_t at = defined(s, c->cases[0], Label), end = block_end(s, at);
        for (; at < end; at += len(s, at))
            if ((op(s, at) == SampledImage || op(s, at) == ImageFetch) && s->w[at + 3] == used[i].image) s->copy[at + 3] = image;
    }
    const uint32_t test[] = {5u << 16 | ULessThan, s->bool_type, below, c->selector, limit};
    memcpy(w + in->n, test, sizeof test), in->n += 5;

    uint32_t br = c->branch_at;
    s->copy[br] = 4u << 16 | BranchConditional, s->copy[br + 1] = below, s->copy[br + 2] = c->cases[0], s->copy[br + 3] = c->otherwise;
    memset(s->dead + br + 4, 1, len(s, br) - 4);
    for (uint32_t i = 1; i < c->n; i++) drop_block(s, c->cases[i]);
    for (uint32_t i = 0; i < c->extra_n; i++) drop_block(s, c->extra[i]);
    for (uint32_t phi = defined(s, merge, Label) + 2; op(s, phi) == Phi; phi += len(s, phi)) {
        uint32_t left = 3;
        for (uint32_t i = 3; i + 1 < len(s, phi); i += 2) {
            int gone = 0;
            for (uint32_t j = 1; j < c->n; j++) gone |= s->w[phi + i + 1] == c->cases[j];
            if (gone) memset(s->dead + phi + i, 1, 2);
            else left += 2;
        }
        s->copy[phi] = left << 16 | Phi;
    }
}

static uint32_t put(uint32_t *out, uint32_t n, const uint32_t *w, uint32_t count) {
    memcpy(out + n, w, count * 4);
    return n + count;
}

uint32_t *bg3_spv_index_textures(const uint32_t *words, uint32_t count, uint32_t *out_count, int *places) {
    if (count < 5 || words[0] != 0x07230203 || words[3] > 1u << 22) return NULL;
    uint32_t big = 0, caps_end = 5, marks_at = 0, function = 0;
    for (uint32_t at = 5; at < count; at += words[at] >> 16) { // most shaders end here
        uint32_t n = words[at] >> 16, o = words[at] & 0xffff;
        if (!n || at + n > count) return NULL;
        big |= o == Switch && n >= 3 + 2 * LEAST;
        if (o == Capability) caps_end = at + n;
        if (!marks_at && ((o >= TypeVoid && o <= TypeForwardPointer) || o == ConstantOp)) marks_at = at;
        if (!function && o == Function) function = at;
    }
    if (!big || !marks_at || !function) return NULL;
    S *s = calloc(1, sizeof *s);
    uint32_t *out = NULL, n = 0;
    if (!s) return NULL;
    s->w = words, s->n = count, s->bound = words[3];
    s->def = calloc(s->bound, 4), s->copy = malloc(count * 4u), s->dead = calloc(count, 1);
    Choice *c = malloc(sizeof *c);
    if (!s->def || !s->copy || !s->dead || !c) goto done;
    memcpy(s->copy, words, count * 4u);
    for (uint32_t at = 5; at < count; at += len(s, at)) {
        uint32_t o = op(s, at), id = o == Label && len(s, at) == 2 ? words[at + 1] : 0;
        if ((o == ConstantOp || o == Load || o == AccessChain || o == IEqual) && len(s, at) > 3) id = words[at + 2];
        if (id && id < s->bound) s->def[id] = at;
        if (o == TypeBool) s->bool_type = words[at + 1];
        if (o == TypeInt && words[at + 2] == 32 && !s->int_type) s->int_type = words[at + 1];
    }
    for (uint32_t at = function; at + 3 < count; at += len(s, at)) {
        if (op(s, at) != SelectionMerge || s->dead[at]) continue;
        c->n = c->extra_n = 0;
        uint32_t next = op(s, at + 3);
        if ((next == Switch && read_switch(s, at, c)) || (next == BranchConditional && len(s, at + 3) == 4 && read_ifs(s, at, c))) replace(s, c);
    }
    if (!s->places) goto done;

    static const uint32_t caps[] = {2u << 16 | Capability, 5301 /* ShaderNonUniform */, 2u << 16 | Capability, 5307 /* SampledImageArrayNonUniformIndexing */,
                                    2u << 16 | Capability, 29 /* SampledImageArrayDynamicIndexing */};
    uint32_t extension[8] = {8u << 16 | Extension};
    memcpy(extension + 1, "SPV_EXT_descriptor_indexing", 28);
    if (!(out = malloc((count + 64 + s->consts_n + s->marks_n * 3 + (uint32_t)s->places * (sizeof s->insert[0].words / 4)) * 4u))) goto done;
    for (uint32_t at = 0, i = 0; at < count; at++) {
        if (at == caps_end) n = put(out, put(out, n, caps, 6), extension, 8);
        if (at == marks_at)
            for (uint32_t m = 0; m < s->marks_n; m++) n = put(out, n, (uint32_t[]){3u << 16 | Decorate, s->marks[m], NON_UNIFORM}, 3);
        if (at == function) n = put(out, n, s->consts, s->consts_n);
        if (i < (uint32_t)s->places && at == s->insert[i].at) n = put(out, n, s->insert[i].words, s->insert[i].n), i++;
        if (!s->dead[at]) out[n++] = s->copy[at];
    }
    out[3] = s->bound;
    *out_count = n, *places = s->places;
done:
    free(c), free(s->def), free(s->copy), free(s->dead), free(s);
    return out;
}
