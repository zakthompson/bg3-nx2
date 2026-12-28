// What was put is found again, also after a new start, after a file that was cut short, and not after damage.
#include "../runtime/src/order_cache.c"
#include <assert.h>
#include <sys/stat.h>

static uint8_t data[100000], got[100000];
static void again(void) { // as in a new start
    if (g_file >= 0) close(g_file);
    free(g_slot);
    g_slot = NULL, g_file = -1, g_tried = g_count = g_unwritten = 0, g_end = 0;
}
static void fill(int i, uint32_t *size) {
    *size = i % 7 ? (uint32_t)(i * 7919 % 90000 + 1) : 0;
    for (uint32_t k = 0; k < *size; k++) data[k] = (uint8_t)(k * 31 + (uint32_t)i);
}
static int check(int i) { // 1: it is there and right
    uint32_t size, n = 0, before = 0, after = 0;
    fill(i, &size);
    const int r = bg3_order_cache_get((OrderKey){(uint64_t)i * 1000003, (uint64_t)i}, got, sizeof got, &n, &before, &after);
    if (r == ORDER_CACHE_NONE) return 0;
    assert(n == size && before == (uint32_t)i * 2 && after == (uint32_t)i && !memcmp(got, data, size) && r == (size ? ORDER_CACHE_FOUND : ORDER_CACHE_NOT_WORTH_IT));
    return 1;
}
static void put(int i) {
    uint32_t size;
    fill(i, &size);
    bg3_order_cache_put((OrderKey){(uint64_t)i * 1000003, (uint64_t)i}, data, size, (uint32_t)i * 2, (uint32_t)i);
}
int main(void) {
    char name[] = "/tmp/order_cache.XXXXXX";
    close(mkstemp(name));
    assert(!check(1)); // without a file
    put(1);
    setenv("BG3_ORDER_CACHE", name, 1);
    again();
    enum { N = 500 };
    for (int i = 0; i < N; i++) assert(!check(i)), put(i), assert(check(i));
    bg3_order_cache_flush();
    again();
    for (int i = 0; i < N; i++) assert(check(i));
    assert(!check(N));
    uint32_t n, b, a;
    assert(!bg3_order_cache_get((OrderKey){1000003, 1}, got, 10, &n, &b, &a)); // no room for it
    // The program ended while the last one was written.
    struct stat s;
    assert(!stat(name, &s) && !truncate(name, s.st_size - 10));
    again();
    for (int i = 0; i < N; i++) assert(check(i) == (i < N - 1));
    put(N - 1), put(N);
    again();
    for (int i = 0; i <= N; i++) assert(check(i));
    // Damage in the data of one: that one is made anew, the others are fine.
    const Entry e = *slot((OrderKey){10 * 1000003, 10});
    assert(lseek(g_file, e.at + 5, SEEK_SET) > 0 && write(g_file, "\xff\xff\xff", 3) == 3);
    assert(!check(10) && check(9) && check(11));
    put(10);
    assert(check(10));
    again();
    for (int i = 0; i <= N; i++) assert(check(i));
    // Something else altogether
    assert(!truncate(name, 0));
    again();
    assert(ready() && write(g_file, data, 1000) == 1000);
    again();
    assert(!check(1));
    put(1);
    again();
    assert(check(1));
    // As many as all places of the game together need, and no more than half of the table.
    enum { MANY = 40000 };
    for (uint32_t i = 0; i < MANY; i++) bg3_order_cache_put((OrderKey){i * 7919ull + (1ull << 40), i}, &i, sizeof i, i + 1, i);
    again();
    int known = 0;
    for (uint32_t i = 0; i < MANY; i++) {
        uint32_t v = 0;
        if (bg3_order_cache_get((OrderKey){i * 7919ull + (1ull << 40), i}, &v, sizeof v, &n, &b, &a) != ORDER_CACHE_FOUND) continue;
        assert(v == i && n == sizeof i && b == i + 1 && a == i), known++;
    }
    assert(known == SLOTS / 2 - 1 && known > 30000 && check(1)); // the one put above is there, too
    unlink(name);
    puts("ok");
}
