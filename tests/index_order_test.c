// runtime/src/index_order.c: the same triangles, each with its front the same way round, and fewer runs of the vertex shader.
// With a file from vk_trace ("indices") as its argument it measures the models of the game instead.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../runtime/src/index_order.c"

static int triangle(const void *a, const void *b) { return memcmp(a, b, 12); }
static void same(const void *a, const void *b, uint32_t n, int bytes) {
    uint32_t *x[2] = {malloc(n * 4), malloc(n * 4)};
    const void *in[2] = {a, b};
    for (int s = 0; s < 2; s++) {
        for (uint32_t i = 0; i < n; i++) x[s][i] = bytes == 4 ? ((const uint32_t *)in[s])[i] : ((const uint16_t *)in[s])[i];
        qsort(x[s], n / 3, 12, triangle);
    }
    assert(!memcmp(x[0], x[1], n * 4));
    free(x[0]), free(x[1]);
}
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
int main(int c, char **v) {
    if (c > 1) {
        FILE *f = fopen(v[1], "rb");
        unsigned long long h[6], b = 0, a = 0;
        double took = 0;
        while (fread(h, sizeof h, 1, f) == 1) {
            if (!h[5]) continue;
            void *in = malloc(h[3] * h[4]), *out = malloc(h[3] * h[4]);
            assert(fread(in, h[4], h[3], f) == h[3]);
            uint32_t before, after;
            double t = ms();
            int better = bg3_index_order(in, out, (uint32_t)h[3], (int)h[4], &before, &after);
            took += ms() - t;
            if (better) same(in, out, (uint32_t)h[3], (int)h[4]);
            b += before, a += better ? after : before;
            free(in), free(out);
        }
        printf("cache of %d: %.2f million runs before, %.2f after; %.0f ms\n", CACHE, b / 1e6, a / 1e6, took);
        return 0;
    }
    enum { W = 200, N = (W - 1) * (W - 1) * 6 }; // a grid, with its triangles shuffled
    static uint32_t in[N], out[N];
    static uint16_t in2[N], out2[N];
    uint32_t n = 0, before, after;
    for (uint32_t y = 0; y + 1 < W; y++) for (uint32_t x = 0; x + 1 < W; x++) {
        uint32_t p = y * W + x + 70000, q[6] = {p, p + W, p + 1, p + 1, p + W, p + W + 1};
        memcpy(in + n, q, sizeof q), n += 6;
    }
    srand(1);
    for (uint32_t i = N / 3 - 1; i; i--) {
        uint32_t j = (uint32_t)rand() % (i + 1), t[3];
        memcpy(t, in + i * 3, 12), memcpy(in + i * 3, in + j * 3, 12), memcpy(in + j * 3, t, 12);
    }
    in[4] = in[3], in[9] = in[10] = in[11]; // triangles without an area happen, too
    assert(bg3_index_order(in, out, N, 4, &before, &after));
    same(in, out, N, 4);
    assert(before > N / 3 * 2.8 && after < N / 3 * 0.85);
    for (uint32_t i = 0; i < N; i++) in2[i] = (uint16_t)(in[i] - 70000 + 20000);
    assert(bg3_index_order(in2, out2, N, 2, &before, &after));
    same(in2, out2, N, 2);
    assert(!bg3_index_order(out, in, N, 4, &before, &after)); // it can't be done much better a second time
    uint32_t odd[4] = {0, 1, 2, 3}, far[3] = {0, 1, 4000000000u};
    assert(!bg3_index_order(odd, out, 4, 4, &before, &after) && !bg3_index_order(far, out, 3, 4, &before, &after));
    puts("ok");
}
