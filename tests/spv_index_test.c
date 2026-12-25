// spv_index_test <in.spv> <out.spv>: rewrites a shader. The script checks the result.
#include "../runtime/src/spv_index.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    static uint32_t in[1 << 20];
    FILE *f = argc == 3 ? fopen(argv[1], "rb") : NULL;
    if (!f) return 2;
    uint32_t n = (uint32_t)fread(in, 4, sizeof in / 4, f), m = 0;
    fclose(f);
    int places = 0;
    uint32_t *out = bg3_spv_index_textures(in, n, &m, &places);
    printf("%d\n", places);
    if (!out) return 0;
    f = fopen(argv[2], "wb");
    int ok = f && fwrite(out, 4, m, f) == m && !fclose(f);
    free(out);
    return !ok;
}
