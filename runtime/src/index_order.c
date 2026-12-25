// The order of a model's triangles, by Tom Forsyth's method ("Linear-Speed Vertex Cache Optimisation"), written from its
// description: the next triangle is the one whose vertices score highest, for having been used lately and for having few
// triangles left. Each triangle keeps the order of its own vertices, so its front stays its front.
#include "index_order.h"
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#ifndef CACHE
#define CACHE 20 // larger ones take longer and gain nothing
#endif
enum { FEW = 32 };
static float g_place[CACHE + 1], g_left[FEW]; // the last place is for "not in the cache"
static void scores(void) {
    for (int i = 0; i < CACHE; i++) g_place[i] = i < 3 ? .75f : powf(1 - (float)(i - 3) / (CACHE - 3), 1.5f);
    for (int i = 1; i < FEW; i++) g_left[i] = 2 / sqrtf((float)i);
}

uint32_t bg3_index_runs(const uint32_t *index, uint32_t count, uint32_t vertices) {
    uint32_t *seen = calloc(vertices, 4), batch = 1, own = 0, triangles = 0, runs = 0;
    if (!seen) return 0;
    for (uint32_t i = 0; i + 2 < count; i += 3) {
        const uint32_t a = index[i], b = index[i + 1], c = index[i + 2];
        uint32_t more = (seen[a] != batch) + (seen[b] != batch && b != a) + (seen[c] != batch && c != a && c != b);
        if (own + more > 32 || triangles == 64) batch++, own = triangles = 0, more = 1u + (b != a) + (c != a && c != b);
        seen[a] = seen[b] = seen[c] = batch, own += more, runs += more, triangles++;
    }
    free(seen);
    return runs;
}

typedef struct { float score; uint32_t first, left; uint8_t place; } Vertex; // its triangles that are left are g[first..first + left]
static int order(const uint32_t *in, uint32_t count, uint32_t vertices, uint32_t *out) {
    const uint32_t triangles = count / 3;
    Vertex *v = calloc(vertices, sizeof *v);
    uint32_t *of = malloc(count * sizeof *of);
    uint8_t *done = calloc(triangles, 1);
    const int ok = v && of && done;
    if (ok) {
        for (uint32_t i = 0; i < count; i++) v[in[i]].left++;
        for (uint32_t i = 0, at = 0; i < vertices; i++) v[i].first = at, at += v[i].left, v[i].left = 0, v[i].place = CACHE;
        for (uint32_t i = 0; i < count; i++) of[v[in[i]].first + v[in[i]].left++] = i / 3;
#define SCORE(x) ((x)->score = (x)->left ? g_place[(x)->place] + ((x)->left < FEW ? g_left[(x)->left] : 2 / sqrtf((float)(x)->left)) : 0)
        for (uint32_t i = 0; i < vertices; i++) SCORE(&v[i]);
        uint32_t cache[CACHE + 3], cached = 0, best = 0, next = 0;
        for (uint32_t k = 0; k < triangles; k++) {
            if (best == UINT32_MAX) {
                while (done[next]) next++;
                best = next;
            }
            const uint32_t *t = in + (size_t)best * 3;
            memcpy(out + (size_t)k * 3, t, 12), done[best] = 1;
            uint32_t now[CACHE + 3], n = 0;
            for (int j = 0; j < 3; j++) {
                Vertex *x = &v[t[j]];
                uint32_t *mine = of + x->first, i = 0;
                while (mine[i] != best) i++;
                mine[i] = mine[--x->left];
                if ((j < 1 || t[j] != t[0]) && (j < 2 || t[j] != t[1])) now[n++] = t[j];
            }
            for (uint32_t j = 0; j < cached; j++) if (cache[j] != t[0] && cache[j] != t[1] && cache[j] != t[2]) now[n++] = cache[j];
            for (uint32_t j = 0; j < n; j++) v[now[j]].place = (uint8_t)(j < CACHE ? j : CACHE), SCORE(&v[now[j]]);
            cached = n < CACHE ? n : CACHE;
            memcpy(cache, now, cached * sizeof *cache);
            float top = -1;
            best = UINT32_MAX;
            for (uint32_t j = 0; j < cached; j++) {
                const Vertex *x = &v[cache[j]];
                for (uint32_t i = 0; i < x->left; i++) {
                    const uint32_t c = of[x->first + i], *u = in + (size_t)c * 3;
                    const float s = v[u[0]].score + v[u[1]].score + v[u[2]].score;
                    if (s > top) top = s, best = c;
                }
            }
        }
    }
    free(v), free(of), free(done);
    return ok;
}

int bg3_index_order(const void *in, void *out, uint32_t count, int bytes, uint32_t *before, uint32_t *after) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, scores);
    *before = *after = 0;
    if (count < 3 || count % 3) return 0;
    uint32_t *index = malloc((size_t)count * 4), *sorted = malloc((size_t)count * 4), low = UINT32_MAX, high = 0;
    int better = 0;
    if (index && sorted) {
        for (uint32_t i = 0; i < count; i++) {
            index[i] = bytes == 4 ? ((const uint32_t *)in)[i] : ((const uint16_t *)in)[i];
            if (index[i] < low) low = index[i];
            if (index[i] > high) high = index[i];
        }
        const uint64_t vertices = (uint64_t)high - low + 1;
        for (uint32_t i = 0; i < count; i++) index[i] -= low;
        if (vertices <= (uint64_t)count * 4 && order(index, count, (uint32_t)vertices, sorted)) {
            *before = bg3_index_runs(index, count, (uint32_t)vertices), *after = bg3_index_runs(sorted, count, (uint32_t)vertices);
            better = *after < *before - *before / 32;
        }
        for (uint32_t i = 0; better && i < count; i++) {
            if (bytes == 4) ((uint32_t *)out)[i] = sorted[i] + low;
            else ((uint16_t *)out)[i] = (uint16_t)(sorted[i] + low);
        }
    }
    free(index), free(sorted);
    return better;
}
