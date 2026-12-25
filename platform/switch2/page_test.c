// BG3_PAGE_TEST=1: how fast the three kinds of memory that the game lives in are when it jumps about in them (../os/page_time.h).
#include "switch2.h"
#include "../os/blocks.h"
#include "../os/linux_api.h"
#include "../os/os.h"
#include "../os/page_time.h"
#include <stdio.h>
#include <string.h>

enum { SPAN = 256 << 20, LARGE = 2 << 20 };
static void tell(const char *what, const uint8_t *at, int call) {
    // 4096 lines are 256 KiB: they fit into a core's own cache, whatever lies between them.
    static const struct { uint32_t lines, step; } plan[] = {{4096, 64}, {4096, 4096}, {4096, 65536}, {1 << 20, 64}, {1 << 20, 256}};
    char text[200];
    int n = 0;
    for (size_t k = 0; k < sizeof plan / sizeof *plan; k++) {
        const double ns = call ? page_time_call(at, plan[k].step, plan[k].lines) : page_time_read(at, plan[k].step, plan[k].lines);
        n += snprintf(text + n, sizeof text - (size_t)n, "; %u every %u: %.1f", plan[k].lines, plan[k].step, ns);
    }
    fprintf(stderr, "[pages] %s at %p, ns each%s\n", what, (const void *)at, text);
}
void switch2_page_test(void) {
    uint8_t *heap = blocks_alloc(SPAN, LARGE);
    if (heap) memset(heap, 1, SPAN), tell("heap, reading", heap, 0), blocks_free(heap, SPAN);
    uint8_t *pieces = lx_mmap(NULL, SPAN, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (pieces != MAP_FAILED) memset(pieces, 1, SPAN), tell("the game's memory, reading", pieces, 0), lx_munmap(pieces, SPAN);
    OsCode c;
    if (!os_code_alloc(&c, SPAN)) {
        for (size_t i = 0; i < SPAN / 4; i++) ((uint32_t *)(void *)c.rw)[i] = 0xd65f03c0; // ret
        if (!os_code_seal(&c)) tell("code, reading", (const uint8_t *)c.exec, 0), tell("code, calling", (const uint8_t *)c.exec, 1);
    }
    fprintf(stderr, "[pages] end\n");
}
