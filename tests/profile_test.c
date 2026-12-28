// The profiler: a thread that computes must turn up in profile.txt under its name, and frames of each kind in their own column.
#include "../platform/os/os.h"
#include "../runtime/src/profile.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

volatile uint64_t bg3_played_from = 1;
static volatile int g_side;
int bg3_ab_side(void) { return g_side; }
uint64_t g_bg3_moved;
static volatile int g_stop;
static volatile uint64_t g_sum;
static void compute(void *unused) {
    (void)unused;
    os_thread_name("Busy_7");
    while (!g_stop) for (int i = 0; i < 1000; i++) g_sum += (uint64_t)i * i;
}
static void put(uint32_t mark) { // a stack with one address
    g_stacks[g_stacks_n] = 1, g_stacks[g_stacks_n + 1] = mark, g_stacks[g_stacks_n + 2] = mark, g_stacks_n += 3;
}
static void only_long_ones(void) {
    static uint32_t place[64];
    g_stacks = place, g_only = 1;
    for (uint32_t frame = 1; frame <= 9; frame++) { // of 4, 5 and 8 something took long
        for (uint32_t i = 0; i < 1 + frame % 2; i++) put(frame);
        if (frame == 4 || frame == 5 || frame == 8) bg3_profile_keep();
        end_stacks(2, 1);
    }
    static const uint32_t want[] = {3, 3, 4, 5, 5, 7, 7, 8}; // each with the one before it
    assert(g_stacks_sure == 3 * 8 && g_kept == 3);
    for (uint32_t i = 0; i < 8; i++) assert(place[3 * i] == (1 | 2 << 8 | 1 << 10) && place[3 * i + 1] == want[i] && place[3 * i + 2] == want[i]);
    g_only = 0, put(10), end_stacks(0, 0), assert(g_stacks_sure == g_stacks_n && g_stacks_from == g_stacks_n);
    g_stacks = NULL, g_stacks_n = g_stacks_from = g_stacks_sure = 0;
}
int main(void) {
    only_long_ones();
    char dir[] = "/tmp/profile_test.XXXXXX", path[64], line[256];
    assert(mkdtemp(dir));
    setenv("BG3_SHOT_DIR", dir, 1);
    setenv("BG3_PROFILE", "1000", 1);
    setenv("BG3_PROFILE_WRITE_S", "1", 1);
    assert(!os_thread_start(compute, NULL, 0x10000));
    for (int i = 0; i < 90; i++) { // 1.8 s: usual, waiting for the chip, too slow
        os_sleep_ns(20000000);
        bg3_profile_frame(i % 3 ? 50 : 20, i % 3 == 1 ? 30 : 0);
    }
    g_stop = 1;
    snprintf(path, sizeof path, "%s/profile.txt", dir);
    FILE *f = fopen(path, "r");
    assert(f);
    unsigned busy = 99, kinds = 0, seen[3] = {0};
    while (fgets(line, sizeof line, f)) {
        unsigned k, frames, i, n[3];
        char which, name[32];
        unsigned long long at;
        if (sscanf(line, "kind %u %u frames", &k, &frames) == 2) kinds += frames > 5;
        else if (sscanf(line, "name %u %31s", &i, name) == 2) busy = strcmp(name, "Busy") ? busy : i;
        else if (sscanf(line, "%c %u %llx %u %u %u", &which, &i, &at, n, n + 1, n + 2) == 6 && which == 'h' && i == busy)
            for (int c = 0; c < 3; c++) seen[c] += n[c];
    }
    fclose(f);
    unlink(path), rmdir(dir);
    printf("frames of %u kinds; the busy thread was seen %u, %u and %u times\n", kinds, seen[0], seen[1], seen[2]);
    assert(kinds == 3 && seen[0] > 5 && seen[1] > 5 && seen[2] > 5);
    puts("ok");
}
