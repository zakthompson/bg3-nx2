// The translator uses ordered loads and stores (LDAR, STLR) in functions that synchronize threads. An LDAR also waits until every STLR
// before it has reached the memory, up to a whole cache miss each time. x86 doesn't promise that: there a load may overtake the
// stores before it. LDAPR (FEAT_LRCPC, on the Switch 2's Cortex-A78C and all Apple chips) keeps what x86 keeps and nothing more.
//
// x86 does keep a load behind a locked instruction. The translator makes those from CASAL, SWPAL, LDADDAL and the like, and Arm's memory
// model orders every later access, LDAPR too, behind the store of such an instruction (herdtools7, aarch64hwreqs.cat, "bob":
// [range([Exp & R & A]; amo; [Exp & W & L])]; po; [Exp & M]). A CASAL that doesn't store has a load that later ones stay behind.
// MFENCE is DMB ISH.
//
// An unaligned address has a way of its own: DMB ISH, LDR, DMB ISH, B. The first waits for all stores before it, which x86 doesn't ask for here either.
// Without it, and with DMB ISHLD behind, the load is kept in order as an LDAPR is. (One such load took 0.27 ms of the drawing threads' time per frame.)
//
//   BG3_QUICK_LOADS=1  each LDAR in the translated code becomes an LDAPR when it is loaded. Can't be done in turns: on the console the code
//                      can't be written to later on.
//   BG3_QUICK_LOADS=2  also, in functions of more than 4 KiB, plain loads and stores (LDR, STR) for those further than 1 KiB from a
//                      CMPXCHG or PAUSE. The translator orders everything in a function because of a single XCHG somewhere in it; with a LOCK XADD
//                      in its place it uses plain ones in large functions anyway. What a locked instruction itself orders stays
//                      ordered. What x86 orders without one doesn't, so this is not strictly right.
#include "quick_loads.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, LARGE = 4096 / 4, NEAR = 1024 / 4 };
static const uint32_t DMB_ISH = 0xd5033bbf;
static int is_constant(const uint8_t *constant, uint64_t i) { return constant[i / 8] >> (i % 8) & 1; }
static int is_sync(uint32_t c) { return c == 0xd503203f /* yield, for PAUSE */ || (c & 0x3fe0fc00) == 0x08e0fc00 /* casal */; }

uint32_t bg3_quick_loads_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size) {
    const char *e = getenv("BG3_QUICK_LOADS");
    const int how = e ? atoi(e) : 0;
    if (how != 1 && how != 2) return 0;
    const uint64_t t0 = os_monotonic_ns(), n = code_size / 4;
    uint32_t *w = (uint32_t *)(void *)code, changed = 0, plain = 0, left = 0, unaligned = 0;
    // Constants lie between the functions, behind the instructions that load them: one that looks like an instruction stays as it is.
    uint8_t *constant = calloc(1, n / 8 + 2);
    if (!constant) return 0;
    for (uint64_t i = 0; i < n; i++) {
        const uint32_t c = w[i];
        if ((c & 0x3b000000) != 0x18000000) continue; // LDR (literal), 4, 8 or 16 bytes
        const int64_t to = (int64_t)i + ((int32_t)(c << 8) >> 13);
        const int words = c >> 30 == 2 && c >> 26 & 1 ? 4 : c >> 30 == 1 ? 2 : 1;
        for (int k = 0; k < words; k++) if (to + k >= 0 && (uint64_t)(to + k) < n) constant[(to + k) / 8] |= (uint8_t)(1u << ((to + k) % 8));
    }
    const Fn *f = (const Fn *)(const void *)(meta + HEADER);
    for (uint32_t k = 0; how == 2 && k < fns; k++) { // they are in the order of their code
        const uint64_t from = f[k].off / 4, to = k + 1 < fns ? f[k + 1].off / 4 : n;
        if (to > n || to < from + LARGE) continue;
        uint64_t next = from, last = 0; // the nearest synchronizing one from here on, and the one before
        int any = 0;
        for (uint64_t i = from; i < to; i++) {
            if (next < i || i == from) for (next = i; next < to && !(is_sync(w[next]) && !is_constant(constant, next)); next++) {}
            if (next == i) { last = i, any = 1; continue; }
            const uint32_t c = w[i], store = (c & 0x3ffffc00) == 0x089ffc00;
            if ((!store && (c & 0x3ffffc00) != 0x08dffc00) || is_constant(constant, i) || (any && i - last <= NEAR) || (next < to && next - i <= NEAR)) continue;
            w[i] = (c & 0xc00003ff) | (store ? 0x39000000 : 0x39400000), plain++;
        }
    }
    for (uint64_t i = 0; i < n; i++) if ((w[i] & 0x3ffffc00) == 0x08dffc00) {
        if (is_constant(constant, i)) left++;
        else w[i] = (w[i] & 0xc00003ff) | 0x38bfc000, changed++;
    }
    for (uint64_t i = 0; i + 3 < n; i++) {
        if (w[i] != DMB_ISH || (w[i + 1] & 0x3ffffc00) != 0x39400000 /* ldr, +0 */ || w[i + 2] != DMB_ISH || w[i + 3] >> 26 != 5 /* b */) continue;
        if (is_constant(constant, i) || is_constant(constant, i + 1) || is_constant(constant, i + 2) || is_constant(constant, i + 3)) continue;
        w[i] = 0xd503201f /* nop */, w[i + 2] = 0xd50339bf /* dmb ishld */, unaligned++;
    }
    free(constant);
    fprintf(stderr, "[loads] %u ordered loads needn't wait for stores any more, nor %u for unaligned addresses, %u loads and stores aren't ordered, %u constants look like one, %.0f ms\n", changed, unaligned, plain, left,
            (double)(os_monotonic_ns() - t0) / 1e6);
    return changed + plain + unaligned;
}
