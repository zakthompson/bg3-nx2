// runtime/src/shadow_model.c: fewer triangles that stay close to the surface, with the same open borders and no new ones.
#include <assert.h>
#include <stdio.h>
#include "../runtime/src/shadow_model.c"

typedef struct { uint32_t a, b; int n; } Side;
static int side(const void *x, const void *y) {
    const Side *a = x, *b = y;
    return a->a != b->a ? (a->a < b->a ? -1 : 1) : a->b != b->b ? (a->b < b->b ? -1 : 1) : 0;
}
// The sides that triangles don't have in both directions: the borders. Vertices at the same place count as one.
static uint32_t borders(const float *p, uint32_t vertices, const uint32_t *x, uint32_t n, Side *s) {
    uint32_t *one = malloc(vertices * 4), k = 0;
    for (uint32_t v = 0; v < vertices; v++)
        for (one[v] = 0; p[one[v] * 3] != p[v * 3] || p[one[v] * 3 + 1] != p[v * 3 + 1] || p[one[v] * 3 + 2] != p[v * 3 + 2];) one[v]++;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t a = one[x[i]], b = one[x[i % 3 == 2 ? i - 2 : i + 1]];
        if (a != b) s[k++] = a < b ? (Side){a, b, 1} : (Side){b, a, -1};
    }
    free(one);
    qsort(s, k, sizeof *s, side);
    uint32_t left = 0;
    for (uint32_t i = 0; i < k;) {
        Side t = s[i++];
        while (i < k && !side(&t, &s[i])) t.n += s[i++].n;
        if (t.n) s[left++] = t;
    }
    return left;
}
static uint32_t check(const char *name, const float *p, uint32_t vertices, const uint32_t *x, uint32_t n, float error) {
    ShadowModel *m = bg3_shadow_model(p, NULL, vertices, x, n);
    assert(m);
    const uint32_t k = bg3_shadow_model_to(m, error), *y = bg3_shadow_model_index(m);
    assert(k <= n && k % 3 == 0);
    for (uint32_t i = 0; i < k; i++) assert(y[i] < vertices);
    Side *a = malloc((n + 1) * sizeof *a), *b = malloc((n + 1) * sizeof *b);
    const uint32_t na = borders(p, vertices, x, n, a), nb = borders(p, vertices, y, k, b);
    assert(na == nb);
    for (uint32_t i = 0; i < na; i++) assert(!side(&a[i], &b[i]) && a[i].n == b[i].n);
    // Every vertex of the old one is still near the new one.
    double far = 0;
    for (uint32_t v = 0; v < vertices; v++) {
        double near = INFINITY;
        for (uint32_t i = 0; i < k; i += 3) near = fmin(near, distance(p + v * 3, p + y[i] * 3, p + y[i + 1] * 3, p + y[i + 2] * 3));
        far = fmax(far, sqrt(near));
    }
    printf("%s: %u triangles, %u with an error of %.3f, at most %.3f away, %u sides on the border\n", name, n / 3, k / 3, error, far, na);
    assert(far <= error * 4);
    free(a), free(b), bg3_shadow_model_free(m);
    return k / 3;
}
enum { N = 48 };
static float p[(N + 1) * (N + 1) * 2][3];
static uint32_t x[N * N * 12];
// A grid of (N+1)^2 vertices; its seams are two rows of vertices at the same place.
static uint32_t grid(uint32_t first, int turned, uint32_t n) {
    for (uint32_t i = 0; i < N; i++)
        for (uint32_t j = 0; j < N; j++) {
            const uint32_t a = first + i * (N + 1) + j, b = a + 1, c = a + N + 1, d = c + 1, t[6] = {a, b, c, c, b, d};
            for (int k = 0; k < 6; k++) x[n++] = t[turned ? 5 - k : k];
        }
    return n;
}
int main(void) {
    const double pi = acos(-1);
    const uint32_t one = (N + 1) * (N + 1);
#define EACH for (int i = 0; i <= N; i++) for (int j = 0; j <= N; j++)
#define AT(base) p[(base) + (uint32_t)(i * (N + 1) + j)]
    EACH { AT(0)[0] = (float)i / N, AT(0)[1] = 0, AT(0)[2] = (float)j / N; }
    uint32_t n = grid(0, 0, 0);
    assert(check("flat", p[0], one, x, n, .01f) < N * N * 2 / 8); // only the border is left, and what joins it

    EACH AT(0)[1] = i > N / 2 ? .5f : 0; // a step: must keep its height
    assert(check("step", p[0], one, x, n, .01f) < N * N);

    EACH { // closed, with a seam and two poles
        const double u = 2 * pi * (j % N) / N, v = pi * i / N, r = i % N ? sin(v) : 0;
        AT(0)[0] = (float)(r * cos(u)), AT(0)[1] = (float)cos(v), AT(0)[2] = (float)(r * sin(u));
    }
    const uint32_t fine = check("ball", p[0], one, x, n, .003f), rough = check("ball", p[0], one, x, n, .03f);
    assert(fine < N * N * 2 && rough < fine / 2 && rough > 20);

    EACH { // a ring
        const double u = 2 * pi * (j % N) / N, v = 2 * pi * (i % N) / N, r = 1 + .3 * cos(v);
        AT(0)[0] = (float)(r * cos(u)), AT(0)[1] = (float)(.3 * sin(v)), AT(0)[2] = (float)(r * sin(u));
    }
    assert(check("ring", p[0], one, x, n, .02f) < N * N);

    EACH { // two sheets, thinner than the error: nothing at the edge may be cut off
        AT(0)[0] = AT(one)[0] = (float)i / N, AT(0)[2] = AT(one)[2] = (float)j / N * .2f;
        AT(0)[1] = 0, AT(one)[1] = i && j && i < N && j < N ? .004f : 0;
    }
    n = grid(one, 1, n);
    check("plate", p[0], one * 2, x, n, .02f);

    // With a texture on it. Laid flat it costs nothing; where it is squeezed together in the middle, or a seam runs, more must stay.
    static float look[(N + 1) * (N + 1) * 2][4];
    n = grid(0, 0, 0);
    uint32_t left[4];
    for (int how = 0; how < 4; how++) {
        EACH {
            const double u = (double)i / N, v = (double)j / N;
            float *l = look[i * (N + 1) + j];
            AT(0)[0] = (float)u, AT(0)[1] = 0, AT(0)[2] = (float)v;
            l[0] = (float)(3 * u + (how == 1 ? .3 * sin(6 * pi * u) : 0)), l[1] = (float)(3 * v), l[2] = how == 3 && i > N / 2 ? 1 : 0, l[3] = 0;
        }
        ShadowModel *t = bg3_shadow_model(p[0], look[0], one, x, n);
        assert(t);
        left[how] = bg3_shadow_model_to(t, .01f) / 3;
        const uint32_t *y = bg3_shadow_model_index(t);
        double most = 0;
        for (uint32_t v = 0; v < one; v++) { // where the texture is now, at each old vertex, in the plane of the grid
            double near = INFINITY;
            for (uint32_t i = 0; i < left[how] * 3; i += 3) {
                const float *a = p[y[i]], *b = p[y[i + 1]], *c = p[y[i + 2]];
                const double d = ((double)b[0] - a[0]) * ((double)c[2] - a[2]) - ((double)c[0] - a[0]) * ((double)b[2] - a[2]);
                const double wb = (((double)p[v][0] - a[0]) * ((double)c[2] - a[2]) - ((double)c[0] - a[0]) * ((double)p[v][2] - a[2])) / d;
                const double wc = (((double)b[0] - a[0]) * ((double)p[v][2] - a[2]) - ((double)p[v][0] - a[0]) * ((double)b[2] - a[2])) / d;
                if (wb < -1e-6 || wc < -1e-6 || wb + wc > 1 + 1e-6) continue;
                double e = 0;
                for (int k = 0; k < 2; k++) e += pow(look[y[i]][k] * (1 - wb - wc) + look[y[i + 1]][k] * wb + look[y[i + 2]][k] * wc - look[v][k], 2);
                near = fmin(near, sqrt(e));
            }
            most = fmax(most, near);
        }
        printf("texture %d: %u triangles, moved by at most %.3f\n", how, left[how], most);
        assert(most < .2); // in its own units, of which the surface has up to 9 to the unit of length
        bg3_shadow_model_free(t);
    }
    assert(left[0] < N * N * 2 / 8 && left[1] > left[0] && left[3] > left[0] && left[1] < N * N);
    { // a seam: two halves with coordinates of their own, at the same places in the middle. It stays, vertex by vertex
        EACH {
            const int half = i > N / 2;
            AT(0)[0] = (float)(half ? i - 1 : i) / N, AT(0)[1] = 0, AT(0)[2] = (float)j / N;
            look[i * (N + 1) + j][0] = (float)(half ? i + 7 : i) / N, look[i * (N + 1) + j][1] = (float)j / N, look[i * (N + 1) + j][2] = 0;
        }
        ShadowModel *t = bg3_shadow_model(p[0], look[0], one, x, n);
        assert(t);
        const uint32_t k = bg3_shadow_model_to(t, .01f), *y = bg3_shadow_model_index(t);
        int kept[2] = {0};
        for (int j = 0; j <= N; j++)
            for (int half = 0; half < 2; half++)
                for (uint32_t i = 0; i < k; i++)
                    if (y[i] == (uint32_t)((N / 2 + half) * (N + 1) + j)) { kept[half]++; break; }
        printf("seam: %u triangles, %d and %d of %d vertices on it\n", k / 3, kept[0], kept[1], N + 1);
        assert(kept[0] == N + 1 && kept[1] == N + 1 && k / 3 < N * N);
        bg3_shadow_model_free(t);
    }
    p[7][1] = NAN; // and what can't be used
    assert(!bg3_shadow_model(p[0], NULL, one * 2, x, n));
    p[7][1] = 0, x[5] = one * 2;
    assert(!bg3_shadow_model(p[0], NULL, one * 2, x, n));
    const uint32_t none[3] = {4, 4, 4};
    ShadowModel *m = bg3_shadow_model(p[0], NULL, one, none, 3);
    assert(m && bg3_shadow_model_to(m, 1) == 0);
    bg3_shadow_model_free(m);
    puts("ok");
    return 0;
}
