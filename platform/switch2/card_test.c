// BG3_CARD_TEST=1: how fast the card reads one of the game's large files, by the size of a step and by how many threads read at once.
#include "switch2.h"
#include "../os/os.h"
#include <malloc.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <switch.h>

void switch2_spread(void); // spread.c
enum { MOST = 6, LARGEST = 4 << 20 };
typedef struct { FsFile *file; int64_t at; size_t step, all; int failed; } Reader;
static void *read_on(void *p) {
    Reader *r = p;
    switch2_spread();
    uint8_t *buf = memalign(0x1000, r->step);
    if (!buf) return r->failed = 1, NULL;
    for (size_t done = 0; done < r->all && !r->failed; done += r->step) {
        u64 got = 0;
        r->failed = R_FAILED(fsFileRead(r->file, r->at + (int64_t)done, buf, r->step, FsReadOption_None, &got)) || got != r->step;
    }
    free(buf);
    return NULL;
}
void switch2_card_test(const char *path) { // from the card's root on
    FsFile file;
    s64 size = 0, at = 0;
    if (R_FAILED(fsFsOpenFile(fsdevGetDeviceFileSystem("sdmc"), path, FsOpenMode_Read, &file)) || R_FAILED(fsFileGetSize(&file, &size))) {
        fprintf(stderr, "[card] can't open %s\n", path);
        return;
    }
    static const struct { int threads, kib, mib; } plan[] = { // mib: for each thread
        {1, 64, 48}, {1, 128, 96}, {1, 256, 128}, {1, 512, 192}, {1, 1024, 256}, {1, 2048, 256}, {1, 4096, 256},
        {2, 128, 64}, {3, 128, 64}, {4, 128, 64}, {2, 1024, 128}, {3, 1024, 128}, {4, 1024, 96}, {6, 1024, 64}, {2, 512, 128}, {3, 512, 96}};
    for (size_t k = 0; k < sizeof plan / sizeof *plan; k++) {
        Reader r[MOST];
        pthread_t t[MOST];
        const size_t all = (size_t)plan[k].mib << 20;
        int made = 0, failed = 0;
        const uint64_t from = os_monotonic_ns();
        for (; made < plan[k].threads; made++, at += (int64_t)all) { // every byte once, so that nothing can come out of a cache
            if (at + (int64_t)all > size) at = 0;
            r[made] = (Reader){&file, at, (size_t)plan[k].kib << 10, all, 0};
            if (pthread_create(&t[made], NULL, read_on, &r[made])) break;
        }
        for (int i = 0; i < made; i++) pthread_join(t[i], NULL), failed += r[i].failed;
        const double s = (double)(os_monotonic_ns() - from) / 1e9, mib = (double)plan[k].mib * made;
        fprintf(stderr, "[card] %d at once, steps of %4d KiB: %4.0f MiB/s, %.2f ms each%s\n", made, plan[k].kib, mib / s,
                s * 1000 * made / (mib * 1024 / plan[k].kib), failed || made < plan[k].threads ? ", FAILED" : "");
    }
    fsFileClose(&file);
    fprintf(stderr, "[card] end\n");
}
