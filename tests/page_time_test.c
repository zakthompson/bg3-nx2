// The order of platform/os/page_time.h visits every line once, and all of them lie inside the range.
#include "../platform/os/page_time.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    static const uint32_t lines[] = {4096, 1 << 20};
    static const uint64_t steps[] = {64, 256, 4096, 65536};
    for (int l = 0; l < 2; l++) {
        uint8_t *seen = calloc(lines[l], 1);
        uint32_t i = 0, n = 0;
        while (!seen[i]) seen[i] = 1, n++, i = page_time_next(i, lines[l]);
        free(seen);
        if (n != lines[l]) return printf("FAILED: %u of %u lines visited\n", n, lines[l]), 1;
        for (int s = 0; s < 4; s++)
            for (uint32_t k = 0; k < lines[l]; k++) {
                const uint64_t at = page_time_at(k, steps[s]);
                if (at < k * steps[s] || at + PAGE_TIME_LINE > (k + 1) * steps[s]) return printf("FAILED: line %u is outside its step of %llu\n", k, (unsigned long long)steps[s]), 1;
            }
    }
    uint8_t *m = malloc(16 << 20);
    memset(m, 1, 16 << 20);
    const double close = page_time_read(m, 64, 4096), far = page_time_read(m, 4096, 4096);
    free(m);
    if (close <= 0 || far <= 0 || close > 1000 || far > 1000) return printf("FAILED: %.1f and %.1f ns\n", close, far), 1;
    printf("ok: %.1f ns close together, %.1f ns one in each 4 KiB\n", close, far);
    return 0;
}
