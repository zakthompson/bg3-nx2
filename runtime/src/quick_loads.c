// The translator uses ordered loads and stores (LDAR, STLR) in functions that synchronize threads. An LDAR also waits until every STLR
// before it has reached the memory, up to a whole cache miss each time. x86 doesn't promise that: there a load may overtake the
// stores before it. LDAPR (FEAT_LRCPC, on the Switch 2's Cortex-A78C and all Apple chips) keeps what x86 keeps and nothing more.
//
// x86 does keep a load behind a locked instruction. The translator makes those from CASAL, SWPAL, LDADDAL and the like, and Arm's memory
// model orders every later access, LDAPR too, behind the store of such an instruction (herdtools7, aarch64hwreqs.cat, "bob":
// [range([Exp & R & A]; amo; [Exp & W & L])]; po; [Exp & M]). A CASAL that doesn't store has a load that later ones stay behind.
// MFENCE is DMB ISH.
//
//   BG3_QUICK_LOADS=1  each LDAR in the translated code becomes an LDAPR when it is loaded. Can't be done in turns: on the console the code
//                      can't be written to later on.
#include "quick_loads.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint32_t bg3_quick_loads_code(uint8_t *code, uint64_t code_size) {
    const char *e = getenv("BG3_QUICK_LOADS");
    if (!e || atoi(e) != 1) return 0;
    const uint64_t t0 = os_monotonic_ns(), n = code_size / 4;
    uint32_t *w = (uint32_t *)(void *)code, changed = 0, left = 0;
    // Constants lie between the functions, behind the instructions that load them: one that looks like an LDAR stays as it is.
    uint8_t *constant = calloc(1, n / 8 + 2);
    if (!constant) return 0;
    for (uint64_t i = 0; i < n; i++) {
        const uint32_t c = w[i];
        if ((c & 0x3b000000) == 0x18000000) { // LDR (literal), 4, 8 or 16 bytes
            const int64_t to = (int64_t)i + ((int32_t)(c << 8) >> 13);
            const int words = c >> 30 == 2 && c >> 26 & 1 ? 4 : c >> 30 == 1 ? 2 : 1;
            for (int k = 0; k < words; k++) if (to + k >= 0 && (uint64_t)(to + k) < n) constant[(to + k) / 8] |= (uint8_t)(1u << ((to + k) % 8));
        } else if ((c & 0x3ffffc00) == 0x08dffc00) {
            if (constant[i / 8] >> (i % 8) & 1) left++;
            else w[i] = (c & 0xc00003ff) | 0x38bfc000, changed++;
        }
    }
    free(constant);
    fprintf(stderr, "[loads] %u ordered loads needn't wait for stores any more, %u constants look like one, %.0f ms\n", changed, left, (double)(os_monotonic_ns() - t0) / 1e6);
    return changed;
}
