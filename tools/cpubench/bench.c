// Runs work.c natively and translated by bg3jit, checks that both give the same answer, and prints the slowdown.
// usage: cpubench <work.so> <bundle from bg3-aot, or - to translate while running>
#include "../../runtime/include/bg3_cpu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#define BASE 0x140000000ull
typedef struct { uint32_t kind, hp; float x, y, vx, vy; uint64_t next, pad; } Ent; // 40 bytes, matches work.c
_Static_assert(sizeof(Ent) == 40, "layout");
uint64_t w_skin(uint8_t *, uint64_t), w_virtual(uint8_t *, uint64_t), w_chase(uint8_t *, uint64_t), w_hash(uint8_t *, uint64_t), w_calls(uint8_t *, uint64_t);
static struct { const char *name, *what; uint64_t (*fn)(uint8_t *, uint64_t); uint64_t n; } T[] = {
    {"w_skin", "SIMD float", w_skin, 3000}, {"w_virtual", "indirect calls", w_virtual, 6000}, {"w_chase", "memory bound", w_chase, 60},
    {"w_hash", "integer, hash map", w_hash, 150}, {"w_calls", "small direct calls", w_calls, 600}};
static void *slurp(const char *p, size_t *n) { FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(1); } fseek(f, 0, SEEK_END); *n = ftell(f); rewind(f); void *b = malloc(*n); if (fread(b, 1, *n, f) != *n) exit(1); fclose(f); return b; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
#define MEM (32u << 20)
static uint8_t *mem;
static void fill(int t) { // same start state before every run
    uint32_t s = 12345; for (uint32_t i = 0; i < MEM / 4; i++) { s = s * 1664525u + 1013904223u; ((uint32_t *)mem)[i] = s; }
    if (t == 0) for (uint32_t i = 0; i < 64 * 256 / 4 + 4096 * 8; i++) ((float *)mem)[i] = (float)(((uint32_t *)mem)[i] >> 20) / 1000.f;
    if (t == 1 || t == 2) {
        uint32_t c = t == 1 ? 4096 : 400000; Ent *e = (Ent *)mem; uint32_t *o = malloc(c * 4);
        for (uint32_t i = 0; i < c; i++) { o[i] = i; s = s * 1664525u + 1013904223u; e[i] = (Ent){s >> 20, s >> 24, (s >> 8) % 90, (s >> 12) % 90, 1.f, 2.f, 0, 0}; }
        for (uint32_t i = c - 1; i; i--) { s = s * 1664525u + 1013904223u; uint32_t j = (s >> 4) % (i + 1), x = o[i]; o[i] = o[j]; o[j] = x; }
        for (uint32_t i = 0; i < c; i++) e[o[i]].next = (uint64_t)&e[o[(i + 1) % c]];
        free(o);
    }
}
static int32_t miss(SeCpu *c, uint64_t t) { fprintf(stderr, "no code for %llx\n", (unsigned long long)t); c->error = SE_TARGET; return SE_TARGET; }
int main(int argc, char **argv) {
    if (argc < 3) return 2;
    size_t n; uint8_t *so = slurp(argv[1], &n), *img = NULL; size_t span = 0;
    uint64_t phoff = *(uint64_t *)(so + 32); int phn = *(uint16_t *)(so + 56);
    for (int i = 0; i < phn; i++) { uint8_t *p = so + phoff + 56 * i; if (*(uint32_t *)p == 1) { size_t e = *(uint64_t *)(p + 16) + *(uint64_t *)(p + 40); if (e > span) span = e; } }
    span = (span + 0xffff) & ~0xffffull;
    img = mmap((void *)BASE, span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (img != (void *)BASE) { fprintf(stderr, "image address is taken (%p)\n", img); return 1; }
    uint64_t dyn = 0;
    for (int i = 0; i < phn; i++) { uint8_t *p = so + phoff + 56 * i; uint32_t ty = *(uint32_t *)p; uint64_t off = *(uint64_t *)(p + 8), va = *(uint64_t *)(p + 16);
        if (ty == 1) memcpy(img + va, so + off, *(uint64_t *)(p + 32)); if (ty == 2) dyn = va; }
    uint64_t sym = 0, str = 0, hash = 0;
    for (uint64_t *d = (uint64_t *)(img + dyn); d[0]; d += 2) { if (d[0] == 6) sym = d[1]; if (d[0] == 5) str = d[1]; if (d[0] == 4) hash = d[1]; if (d[0] == 7 || d[0] == 23) { fprintf(stderr, "unexpected relocations\n"); return 1; } }
    if (w64_jit_init(BASE, img, span, NULL)) return 1;
    if (strcmp(argv[2], "-")) { size_t bn; uint8_t *b = slurp(argv[2], &bn); *(uint64_t *)(b + 16) = span; w64_jit_set_aot_bundle(b, bn); printf("%d functions loaded from the bundle\n", w64_jit_open_cache("")); }
    mem = aligned_alloc(65536, MEM); uint8_t *stack = aligned_alloc(65536, 1 << 20); static SeCpu c; int bad = 0;
    c.dispatch = miss; c.mxcsr = 0x1f80; c.flags = 2; c.step_limit = ~0ull; c.call_limit = 100000;
    printf("%-10s %-20s %9s %11s %9s\n", "test", "", "native ms", "translated", "slowdown");
    for (int t = 0; t < 5; t++) {
        uint64_t va = 0; for (uint32_t i = 1; i < *(uint32_t *)(img + hash + 4); i++) { uint8_t *s = img + sym + 24 * i; if (!strcmp((char *)img + str + *(uint32_t *)s, T[t].name)) va = BASE + *(uint64_t *)(s + 8); }
        double bn = 1e9, bt = 1e9; uint64_t rn = 0, rt = 0;
        for (int k = 0; k < 5; k++) {
            fill(t); double a = now(); rn = T[t].fn(mem, T[t].n); a = now() - a; if (a < bn) bn = a;
            fill(t); uint64_t *sp = (uint64_t *)(stack + (1 << 20) - 64) - 1; *sp = BG3_RET_SENTINEL;
            c.r[R_RSP] = (uint64_t)sp; c.r[R_RDI] = (uint64_t)mem; c.r[R_RSI] = T[t].n;
            a = now(); int rc = w64_jit_call(&c, va); a = now() - a; if (a < bt) bt = a; rt = c.r[R_RAX];
            if (rc || c.error || c.rip != BG3_RET_SENTINEL) { printf("%s failed: rc %d error %d rip %llx\n", T[t].name, rc, c.error, (unsigned long long)c.rip); return 1; }
        }
        printf("%-10s %-20s %9.1f %11.1f %8.2fx  %s\n", T[t].name, T[t].what, bn, bt, bt / bn, rn == rt ? "same result" : "WRONG RESULT"); bad |= rn != rt;
    }
    return bad;
}
