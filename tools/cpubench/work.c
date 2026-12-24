// Workloads shaped like game code. Built twice from this file: natively, and as x86-64 that bg3jit translates.
// No libc and no globals that need relocation, so the x86-64 build is a plain position-independent image.
typedef unsigned long long u64; typedef unsigned int u32; typedef unsigned char u8;
#ifdef __x86_64__
#include <xmmintrin.h>
typedef __m128 v4;
#define add _mm_add_ps
#define mul _mm_mul_ps
#define splat _mm_set1_ps
#define lane(v, i) _mm_shuffle_ps(v, v, _MM_SHUFFLE(i, i, i, i))
#else
#include <arm_neon.h>
typedef float32x4_t v4;
#define add vaddq_f32
#define mul vmulq_f32
#define splat vdupq_n_f32
#define lane(v, i) vdupq_laneq_f32(v, i)
#endif
#define API __attribute__((visibility("default"), noinline))

// 1. Skinning: 4x4 matrix blend and transform, SIMD float
API u64 w_skin(u8 *mem, u64 n) {
    v4 *mat = (v4 *)mem, *pos = (v4 *)(mem + 64 * 256), *out = (v4 *)(mem + 64 * 256 + 16 * 4096);
    for (u64 it = 0; it < n; it++)
        for (u32 i = 0; i < 4096; i++) {
            v4 *a = mat + 4 * (i & 255), *b = mat + 4 * ((i * 7) & 255), p = pos[i], r;
            v4 half = splat(0.5f);
            r = mul(add(mul(a[0], half), mul(b[0], half)), lane(p, 0));
            r = add(r, mul(add(mul(a[1], half), mul(b[1], half)), lane(p, 1)));
            r = add(r, mul(add(mul(a[2], half), mul(b[2], half)), lane(p, 2)));
            out[i] = add(r, add(mul(a[3], half), mul(b[3], half)));
        }
    u64 h = 0; for (u32 i = 0; i < 4096 * 4; i++) h = h * 31 + ((u32 *)out)[i];
    return h;
}

// 2. Entity updates through function pointers (indirect calls)
typedef struct Ent { u32 kind, hp; float x, y, vx, vy; struct Ent *next; u64 pad; } Ent;
typedef u32 (*Upd)(Ent *, u32);
#define N __attribute__((noinline)) static
N u32 u0(Ent *e, u32 t) { e->x += e->vx * 0.016f; return e->hp + t; }
N u32 u1(Ent *e, u32 t) { e->y += e->vy * 0.016f; if (e->y > 100.f) e->vy = -e->vy; return e->hp ^ t; }
N u32 u2(Ent *e, u32 t) { e->hp = e->hp > 3 ? e->hp - 1 : 100; return e->hp * t; }
N u32 u3(Ent *e, u32 t) { float d = e->x * e->x + e->y * e->y; if (d > 1e4f) { e->x *= .5f; e->y *= .5f; } return (u32)(e->x * 4.f) + t; }
API u64 w_virtual(u8 *mem, u64 n) {
    Upd tab[4]; tab[0] = u0; tab[1] = u1; tab[2] = u2; tab[3] = u3;
    __asm__ volatile("" : : "r"(tab) : "memory");
    Ent *e = (Ent *)mem; u64 h = 0;
    for (u64 it = 0; it < n; it++) for (u32 i = 0; i < 4096; i++) h += tab[e[i].kind & 3](&e[i], (u32)it);
    return h;
}

// 3. Pointer chasing over 16 MB with branches (scene graph, linked lists)
API u64 w_chase(u8 *mem, u64 n) {
    Ent *e = (Ent *)mem; u64 h = 0;
    for (u64 it = 0; it < n * 100000; it++) { h += e->hp; if (e->hp & 1) h ^= it; e = e->next; }
    return h;
}

// 4. Hash map insert and lookup (integer)
API u64 w_hash(u8 *mem, u64 n) {
    u64 *t = (u64 *)mem, h = 0; enum { M = 65535 };
    for (u64 it = 0; it < n; it++) {
        for (u32 i = 0; i <= M; i++) t[i] = 0;
        for (u64 k = 1; k < 32768; k++) { u64 x = k * 0x9E3779B97F4A7C15ull; u32 i = (u32)(x >> 48); while (t[i]) i = (i + 1) & M; t[i] = x | 1; }
        for (u64 k = 1; k < 65536; k++) { u64 x = k * 0x9E3779B97F4A7C15ull | 1; u32 i = (u32)(x >> 48); while (t[i] && t[i] != x) i = (i + 1) & M; h += t[i] != 0; }
    }
    return h;
}

// 5. Many small direct calls and byte work (parsers, strings, script VM)
N u32 step(const u8 *p, u32 s) { u8 c = *p; if (c < 64) return s + c; if (c < 128) return s ^ (c << 3); if (c < 192) return (s << 5 | s >> 27) + c; return s * 33u; }
N u32 rec(const u8 *p, u32 lo, u32 hi, u32 s) { if (hi - lo < 4) { while (lo < hi) s = step(p + lo++, s); return s; } u32 m = (lo + hi) / 2; return rec(p, m, hi, rec(p, lo, m, s)); }
API u64 w_calls(u8 *mem, u64 n) { u64 h = 0; for (u64 it = 0; it < n; it++) h += rec(mem, 0, 65536, (u32)it); return h; }
