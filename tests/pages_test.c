// Random allocations and frees, checked against a copy of what should be there.
#include "../platform/os/pages.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { N = 40000 };
static struct { uint8_t *p; int pages; uint8_t tag; } a[N];

static void check(int i) {
    for (int k = 0; k < a[i].pages; k++) assert(a[i].p[(size_t)k * PAGES_PAGE] == a[i].tag && a[i].p[(size_t)(k + 1) * PAGES_PAGE - 1] == a[i].tag);
}
static void take(int i) {
    int r = rand();
    a[i].pages = r % 100 ? 1 + r % 3 : 1 + rand() % 256;
    a[i].tag = (uint8_t)rand();
    a[i].p = pages_alloc((size_t)a[i].pages * PAGES_PAGE - (size_t)(r % 4000));
    assert(a[i].p && (uintptr_t)a[i].p % PAGES_PAGE == 0);
    memset(a[i].p, a[i].tag, (size_t)a[i].pages * PAGES_PAGE);
}
int main(void) {
    srand(1);
    size_t used = 0;
    for (int i = 0; i < N; i++) take(i);
    for (int i = 0; i < N; i++) used += (size_t)a[i].pages * PAGES_PAGE;
    printf("%zu MiB in use, %zu MiB taken\n", used >> 20, pages_taken() >> 20);
    assert(pages_taken() < used * 11 / 10 + PAGES_CHUNK);
    for (int round = 0; round < 100000; round++) {
        int i = rand() % N;
        check(i);
        if (a[i].pages > 1 && round % 3 == 0) { // give back only the end
            assert(pages_free(a[i].p + PAGES_PAGE, (size_t)(a[i].pages - 1) * PAGES_PAGE));
            a[i].pages = 1;
            continue;
        }
        assert(pages_free(a[i].p, (size_t)a[i].pages * PAGES_PAGE));
        take(i);
    }
    for (int i = 0; i < N; i++) check(i), assert(pages_free(a[i].p, (size_t)a[i].pages * PAGES_PAGE));
    assert(pages_taken() == PAGES_CHUNK);
    int here;
    assert(!pages_free(&here, 1) && !pages_owns(&here, 1) && !pages_alloc(PAGES_MOST + 1));
    puts("pages_test: ok");
}
