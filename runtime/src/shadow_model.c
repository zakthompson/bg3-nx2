// Fewer triangles for shadow maps, by collapsing edges in the order of the error that makes (Garland and Heckbert, "Surface
// Simplification Using Quadric Error Metrics"), written from the description. A vertex only ever moves onto another one, so
// the result uses the game's own vertices. Several edges collapse in one pass over the model, each vertex at most once.
//
// Only the position matters in a shadow map, so vertices at the same place count as one. That also closes the seams.
// Where a texture cuts holes its coordinates matter, too (`look`): then only vertices that also agree in these count as one, so that seams of
// the texture are borders, and nothing may move by which the texture would shift further than the surface may.
// An open border stays exactly as it is: another model may continue there, and light would come through a gap.
#include "shadow_model.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct { double xx, yy, zz, xy, xz, yz, x, y, z, c, w; } Quadric; // the squares of the distances to planes, with weights
typedef struct { uint32_t from, to; float cost; } Edge;
struct ShadowModel {
    uint32_t vertices, count;
    float (*p)[3], (*look)[4]; // look: NULL if only the position matters
    float *moved; // with it: how far the texture has shifted around each vertex, at the most
    uint32_t *index, *first, *of, *to; // the triangles of vertex v are of[first[v]..first[v + 1]]; where v goes in this pass
    Quadric *q;
    uint8_t *border, *busy;
    Edge *edge, *sorted;
    uint32_t at[1 << 13]; // for sort_edges; the thread has a small stack
};

void bg3_shadow_model_free(ShadowModel *m) {
    if (!m) return;
    free(m->p), free(m->look), free(m->moved), free(m->index), free(m->first), free(m->of), free(m->to), free(m->q), free(m->border), free(m->busy), free(m->edge), free(m->sorted), free(m);
}
const uint32_t *bg3_shadow_model_index(const ShadowModel *m) { return m->index; }

static void normal(const float *a, const float *b, const float *c, double *n) {
    const double u[3] = {(double)b[0] - a[0], (double)b[1] - a[1], (double)b[2] - a[2]}, v[3] = {(double)c[0] - a[0], (double)c[1] - a[1], (double)c[2] - a[2]};
    n[0] = u[1] * v[2] - u[2] * v[1], n[1] = u[2] * v[0] - u[0] * v[2], n[2] = u[0] * v[1] - u[1] * v[0];
}
static void triangles_of(ShadowModel *m) {
    memset(m->first, 0, ((size_t)m->vertices + 2) * sizeof *m->first);
    for (uint32_t i = 0; i < m->count; i++) m->first[m->index[i] + 2]++;
    for (uint32_t i = 2; i < m->vertices + 2; i++) m->first[i] += m->first[i - 1];
    for (uint32_t i = 0; i < m->count; i++) m->of[m->first[m->index[i] + 1]++] = i / 3;
}
// Whether a triangle goes from a to b.
static int goes(const ShadowModel *m, uint32_t a, uint32_t b) {
    for (uint32_t i = m->first[a]; i < m->first[a + 1]; i++) {
        const uint32_t *t = m->index + (size_t)m->of[i] * 3;
        if ((t[0] == a && t[1] == b) || (t[1] == a && t[2] == b) || (t[2] == a && t[0] == b)) return 1;
    }
    return 0;
}
static uint32_t hash_position(const uint32_t *p) {
    uint64_t h = (p[0] * 0x9e3779b97f4a7c15ull ^ p[1]) * 0xff51afd7ed558ccdull;
    h = (h ^ h >> 32 ^ p[2]) * 0xc4ceb9fe1a85ec53ull;
    return (uint32_t)(h >> 32);
}
static int join(ShadowModel *m) { // vertices at the same place; m->to gets which one stands for each
    uint32_t size = 1;
    while (size < m->vertices * 2) size *= 2;
    uint32_t *table = malloc((size_t)size * sizeof *table);
    if (!table) return 0;
    memset(table, 0xff, (size_t)size * sizeof *table);
    for (uint32_t v = 0; v < m->vertices; v++) m->to[v] = UINT32_MAX;
    int ok = 1;
    for (uint32_t i = 0; i < m->count && ok; i++) {
        const uint32_t v = m->index[i];
        if (m->to[v] != UINT32_MAX) continue;
        for (int k = 0; k < 3; k++) {
            m->p[v][k] += 0.f; // -0 becomes 0
            if (!isfinite(m->p[v][k])) ok = 0;
        }
        for (int k = 0; k < 4 && m->look; k++) {
            m->look[v][k] += 0.f;
            if (!isfinite(m->look[v][k])) ok = 0;
        }
        uint32_t bits[3], uv[2] = {0};
        memcpy(bits, m->p[v], 12);
        if (m->look) memcpy(uv, m->look[v], 8);
        bits[0] ^= uv[0] * 0x9e3779b1u, bits[1] ^= uv[1] * 0x85ebca77u;
        uint32_t h = hash_position(bits) & (size - 1);
        while (table[h] != UINT32_MAX && (memcmp(m->p[table[h]], m->p[v], 12) || (m->look && memcmp(m->look[table[h]], m->look[v], 8)))) h = (h + 1) & (size - 1);
        if (table[h] == UINT32_MAX) table[h] = v;
        m->to[v] = table[h];
    }
    free(table);
    return ok;
}
static void drop_flat(ShadowModel *m) { // follows m->to, and leaves out triangles that have become lines
    uint32_t n = 0;
    for (uint32_t i = 0; i + 2 < m->count; i += 3) {
        const uint32_t a = m->to[m->index[i]], b = m->to[m->index[i + 1]], c = m->to[m->index[i + 2]];
        if (a == b || b == c || c == a) continue;
        m->index[n] = a, m->index[n + 1] = b, m->index[n + 2] = c, n += 3;
    }
    m->count = n;
}
ShadowModel *bg3_shadow_model(const float *position, const float *look, uint32_t vertices, const uint32_t *index, uint32_t count) {
    ShadowModel *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->vertices = vertices, m->count = count - count % 3;
    m->p = malloc((size_t)vertices * sizeof *m->p), m->index = malloc((size_t)count * 4 + 4), m->first = malloc(((size_t)vertices + 2) * 4);
    m->of = malloc((size_t)count * 4 + 4), m->to = malloc((size_t)vertices * 4 + 4), m->q = calloc(vertices, sizeof *m->q);
    m->border = calloc(vertices, 1), m->busy = calloc(vertices, 1), m->edge = malloc((size_t)count * sizeof(Edge)), m->sorted = malloc((size_t)count * sizeof(Edge));
    m->look = look ? malloc((size_t)vertices * sizeof *m->look) : NULL;
    m->moved = look ? calloc(vertices, sizeof *m->moved) : NULL;
    if (!m->p || (look && (!m->look || !m->moved)) || !m->index || !m->first || !m->of || !m->to || !m->q || !m->border || !m->busy || !m->edge || !m->sorted) return bg3_shadow_model_free(m), NULL;
    if (look) memcpy(m->look, look, (size_t)vertices * sizeof *m->look);
    memcpy(m->p, position, (size_t)vertices * sizeof *m->p), memcpy(m->index, index, (size_t)m->count * 4);
    for (uint32_t i = 0; i < m->count; i++) if (index[i] >= vertices) return bg3_shadow_model_free(m), NULL;
    if (!join(m)) return bg3_shadow_model_free(m), NULL;
    drop_flat(m), triangles_of(m);
    for (uint32_t i = 0; i < m->count; i += 3) {
        const uint32_t *t = m->index + i;
        double n[3];
        normal(m->p[t[0]], m->p[t[1]], m->p[t[2]], n);
        const double l = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (int j = 0; j < 3; j++)
            if (!goes(m, t[(j + 1) % 3], t[j])) m->border[t[j]] = m->border[t[(j + 1) % 3]] = 1;
        if (l <= 0) continue;
        const float *a = m->p[t[0]];
        const double x = n[0] / l, y = n[1] / l, z = n[2] / l, d = -(x * a[0] + y * a[1] + z * a[2]);
        double w = 0; // the longest edge counts, not the area: else the narrow sides of a thin plate couldn't hold its corners
        for (int j = 0; j < 3; j++) {
            const float *b = m->p[t[j]], *c = m->p[t[(j + 1) % 3]];
            const double e[3] = {(double)b[0] - c[0], (double)b[1] - c[1], (double)b[2] - c[2]}, e2 = e[0] * e[0] + e[1] * e[1] + e[2] * e[2];
            if (e2 > w) w = e2;
        }
        const Quadric q = {w * x * x, w * y * y, w * z * z, w * x * y, w * x * z, w * y * z, w * x * d, w * y * d, w * z * d, w * d * d, w};
        for (int j = 0; j < 3; j++)
            for (size_t k = 0; k < sizeof q / sizeof(double); k++) ((double *)&m->q[t[j]])[k] += ((const double *)&q)[k];
    }
    return m;
}

// The square of the distance, on average, of the surface that belongs to `from` when it is where `to` is.
static float cost(const ShadowModel *m, uint32_t from, uint32_t to) {
    if (m->border[from]) return INFINITY;
    const Quadric *q = &m->q[from];
    if (q->w <= 0) return 0;
    const double x = m->p[to][0], y = m->p[to][1], z = m->p[to][2];
    const double e = q->xx * x * x + q->yy * y * y + q->zz * z * z + 2 * (q->xy * x * y + q->xz * x * z + q->yz * y * z + q->x * x + q->y * y + q->z * z) + q->c;
    return e > 0 ? (float)(e / q->w) : 0;
}
// Whether a triangle would turn over, or bend by more than about 75 degrees, or become a line.
static int turns(const ShadowModel *m, uint32_t from, uint32_t to) {
    for (uint32_t i = m->first[from]; i < m->first[from + 1]; i++) {
        const uint32_t *t = m->index + (size_t)m->of[i] * 3;
        const uint32_t v[3] = {m->to[t[0]], m->to[t[1]], m->to[t[2]]};
        if (v[0] == to || v[1] == to || v[2] == to || v[0] == v[1] || v[1] == v[2] || v[2] == v[0]) continue; // goes away
        double a[3], b[3];
        normal(m->p[v[0]], m->p[v[1]], m->p[v[2]], a);
        normal(m->p[v[0] == from ? to : v[0]], m->p[v[1] == from ? to : v[1]], m->p[v[2] == from ? to : v[2]], b);
        const double ab = a[0] * b[0] + a[1] * b[1] + a[2] * b[2], aa = a[0] * a[0] + a[1] * a[1] + a[2] * a[2], bb = b[0] * b[0] + b[1] * b[1] + b[2] * b[2];
        if (ab <= .25 * sqrt(aa * bb)) return 1;
    }
    return 0;
}
static double dot(const double *a, const double *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
// The square of the distance of a point from a triangle, both with the point as the origin.
static double distance(const float *at, const float *pa, const float *pb, const float *pc) {
    double a[3], b[3], c[3], ab[3], ac[3], bc[3], n[3], best = INFINITY;
    for (int k = 0; k < 3; k++) a[k] = (double)pa[k] - at[k], b[k] = (double)pb[k] - at[k], c[k] = (double)pc[k] - at[k], ab[k] = b[k] - a[k], ac[k] = c[k] - a[k], bc[k] = c[k] - b[k];
    normal(pa, pb, pc, n);
    const double nn = dot(n, n), na = dot(n, a);
    const double *corner[3] = {a, b, c}, *side[3] = {ab, bc, ac};
    int inside = nn > 0;
    for (int i = 0; i < 3 && inside; i++) { // the origin's place on the plane is n * na / nn
        const double *p = corner[i], *q = corner[(i + 1) % 3];
        const double u[3] = {q[0] - p[0], q[1] - p[1], q[2] - p[2]}, v[3] = {n[0] * na / nn - p[0], n[1] * na / nn - p[1], n[2] * na / nn - p[2]};
        const double x[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        inside = dot(x, n) >= 0;
    }
    if (inside) return na * na / nn;
    const double *start[3] = {a, b, a};
    for (int i = 0; i < 3; i++) {
        const double l = dot(side[i], side[i]);
        double t = l > 0 ? -dot(start[i], side[i]) / l : 0;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        const double p[3] = {start[i][0] + side[i][0] * t, start[i][1] + side[i][1] * t, start[i][2] + side[i][2] * t}, d = dot(p, p);
        if (d < best) best = d;
    }
    return best;
}
// How far a triangle's texture would be from where it was at `from`. INFINITY if the weights differ by more than a quarter.
static double shift(const ShadowModel *m, uint32_t from, const uint32_t *v) {
    if (!m->look) return 0;
    double p[3][3], n[3], w[3], sum = 0, per = 0;
    for (int j = 0; j < 3; j++) for (int k = 0; k < 3; k++) p[j][k] = (double)m->p[v[j]][k] - m->p[from][k];
    normal(m->p[v[0]], m->p[v[1]], m->p[v[2]], n);
    for (int j = 0; j < 3; j++) { // how much of each corner there is at the origin
        const double *b = p[(j + 1) % 3], *c = p[(j + 2) % 3], x[3] = {b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2], b[0] * c[1] - b[1] * c[0]};
        const double a = dot(n, x);
        sum += w[j] = a > 0 ? a : 0;
    }
    if (!(sum > 0)) return INFINITY;
    double at[4] = {0};
    for (int j = 0; j < 3; j++) {
        const float *a = m->look[v[j]], *b = m->look[v[(j + 1) % 3]];
        const double e[3] = {p[j][0] - p[(j + 1) % 3][0], p[j][1] - p[(j + 1) % 3][1], p[j][2] - p[(j + 1) % 3][2]}, l = dot(e, e);
        const double t = ((double)a[0] - b[0]) * ((double)a[0] - b[0]) + ((double)a[1] - b[1]) * ((double)a[1] - b[1]);
        if (l > 0 && t / l > per) per = t / l; // the square of what the texture moves on by in a unit of length
        for (int k = 0; k < 4; k++) at[k] += w[j] / sum * a[k];
    }
    const float *was = m->look[from];
    if (fabs(at[2] - was[2]) > .25 || fabs(at[3] - was[3]) > .25) return INFINITY;
    const double off = (at[0] - was[0]) * (at[0] - was[0]) + (at[1] - was[1]) * (at[1] - was[1]);
    return off <= 1e-12 ? 0 : sqrt(off / per);
}
// Whether the surface around `to` would still come close to where `from` was. The planes don't tell: those of a thin tip run
// along it, so that it could be cut off for nothing.
// The same for the texture, with all that it has shifted before.
static int stays(ShadowModel *m, uint32_t from, uint32_t to, double most) {
    double least = INFINITY;
    const uint32_t around[2] = {from, to};
    for (int k = 0; k < 2; k++)
        for (uint32_t i = m->first[around[k]]; i < m->first[around[k] + 1]; i++) {
            const uint32_t *t = m->index + (size_t)m->of[i] * 3;
            uint32_t v[3];
            for (int j = 0; j < 3; j++) v[j] = m->to[t[j]] == from ? to : m->to[t[j]];
            if (v[0] != v[1] && v[1] != v[2] && v[2] != v[0] && distance(m->p[from], m->p[v[0]], m->p[v[1]], m->p[v[2]]) <= most) {
                if (!m->look) return 1;
                least = fmin(least, shift(m, from, v));
            }
        }
    if (!m->look || (least += m->moved[from]) > sqrt(most)) return 0;
    if (least > m->moved[to]) m->moved[to] = (float)least;
    return 1;
}
static uint32_t key(float cost) {
    uint32_t bits;
    memcpy(&bits, &cost, 4);
    return bits >> 18;
}
static void sort_edges(ShadowModel *m, uint32_t n) { // by the upper bits of the cost (its exponent and five more), which is close enough
    uint32_t *at = m->at;
    memset(at, 0, sizeof m->at);
    for (uint32_t i = 0; i < n; i++) at[key(m->edge[i].cost)]++;
    for (uint32_t i = 0, sum = 0; i < 1 << 13; i++) sum += at[i], at[i] = sum - at[i];
    for (uint32_t i = 0; i < n; i++) m->sorted[at[key(m->edge[i].cost)]++] = m->edge[i];
}
uint32_t bg3_shadow_model_to(ShadowModel *m, float error) {
    const float most = error * error;
    for (int pass = 0; pass < 60 && m->count; pass++) {
        triangles_of(m);
        uint32_t n = 0;
        for (uint32_t i = 0; i < m->count; i++) {
            const uint32_t a = m->index[i], b = m->index[i % 3 == 2 ? i - 2 : i + 1];
            if (a > b && !(m->border[a] && m->border[b])) continue; // its other triangle has it, too
            const float ab = cost(m, a, b), ba = cost(m, b, a);
            const Edge e = ab <= ba ? (Edge){a, b, ab} : (Edge){b, a, ba};
            if (e.cost <= most) m->edge[n++] = e;
        }
        if (!n) break;
        sort_edges(m, n);
        // Not all at once: the cheap ones first, and then those next to them are looked at again.
        const float now = m->sorted[n / 3].cost * 1.5f;
        const float limit = now < most ? now : most;
        for (uint32_t v = 0; v < m->vertices; v++) m->to[v] = v;
        memset(m->busy, 0, m->vertices);
        uint32_t gone = 0;
        for (uint32_t i = 0; i < n && m->sorted[i].cost <= limit; i++) {
            const uint32_t from = m->sorted[i].from, to = m->sorted[i].to;
            if (m->busy[from] || m->busy[to] || turns(m, from, to) || !stays(m, from, to, most * 2)) continue;
            m->busy[from] = m->busy[to] = 1, m->to[from] = to, gone++;
            for (size_t k = 0; k < sizeof(Quadric) / sizeof(double); k++) ((double *)&m->q[to])[k] += ((const double *)&m->q[from])[k];
        }
        drop_flat(m);
        if (gone * 200 < m->count / 3 && limit >= most) break; // under half a percent
        if (!gone) break;
    }
    return m->count;
}
