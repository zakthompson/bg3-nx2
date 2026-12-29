// See translate.h. The translator is jit/, built without an operating system as part of rt/.
#include "translate.h"
#include "../../platform/os/os.h"
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct { const uint8_t *data; size_t size; } File;
uintptr_t bg3_rt_translate(const File files[3], size_t threads, File parts[2]);
void bg3_rt_translate_free(uintptr_t done);
size_t bg3_rt_translate_done(void);
void bg3_rt_translate_stop(int stop);
uint64_t bg3_rt_translator(void);
enum { FUNCTIONS = 376337 };

int bg3_translate_percent(void) { // the rest is for linking and writing
    const size_t n = bg3_rt_translate_done();
    return (int)((n < FUNCTIONS ? n : FUNCTIONS) * 95 / FUNCTIONS);
}
void bg3_translate_stop(int stop) { bg3_rt_translate_stop(stop); }
int bg3_translation_fits(const char *nxi) {
    struct { char magic[8]; uint32_t numbers[6]; uint64_t code_offset, code_size, main_span, pads; } h; // nxi.rs: Header
    uint64_t made_by = 0;
    struct stat st;
    const int f = open(nxi, O_RDONLY);
    if (f < 0) return 0;
    const int fits = read(f, &h, sizeof h) == (ssize_t)sizeof h && !memcmp(h.magic, "BG3NXI\0", 8) && !fstat(f, &st) && h.code_offset > sizeof h &&
        (uint64_t)st.st_size == h.code_offset + h.code_size && lseek(f, (off_t)h.code_offset - 8, SEEK_SET) >= 0 &&
        read(f, &made_by, 8) == 8 && made_by == bg3_rt_translator();
    close(f);
    return fits;
}

void bg3_rt_yield(void) { os_sleep_ns(20000); } // not only to threads of the same priority: the one with the lock may have a lower one
typedef struct { void (*f)(void *, size_t); void *to; size_t next; int left; } Threads;
static void one(void *p) {
    Threads *t = p;
    os_thread_name("Translate");
    t->f(t->to, __atomic_fetch_add(&t->next, 1, __ATOMIC_RELAXED));
    __atomic_fetch_sub(&t->left, 1, __ATOMIC_RELEASE); // the last thing it does with t
}
void bg3_rt_threads(size_t n, void (*f)(void *, size_t), void *to) {
    Threads t = {f, to, 0, (int)n};
    for (size_t i = 0; i < n; i++)
        if (os_thread_start(one, &t, 4 << 20)) one(&t); // none to be had: here, then
    while (__atomic_load_n(&t.left, __ATOMIC_ACQUIRE)) os_sleep_ns(2000000);
}

static uint8_t *read_file(const char *dir, const char *name, size_t *size) {
    char path[600];
    struct stat st;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    const int f = open(path, O_RDONLY);
    uint8_t *b = f >= 0 && !fstat(f, &st) && st.st_size > 0 ? malloc((size_t)st.st_size) : NULL;
    size_t at = 0;
    while (b && at < (size_t)st.st_size) {
        const ssize_t n = read(f, b + at, (size_t)st.st_size - at < 8 << 20 ? (size_t)st.st_size - at : 8 << 20);
        if (n <= 0) free(b), b = NULL;
        else at += (size_t)n;
    }
    if (f >= 0) close(f);
    if (!b) fprintf(stderr, "[translate] can't read %s\n", path);
    *size = at;
    return b;
}
static int write_file(const char *path, const File parts[2]) {
    const int f = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    int ok = f >= 0;
    for (int i = 0; i < 2; i++)
        for (size_t at = 0; ok && at < parts[i].size;) {
            const ssize_t n = write(f, parts[i].data + at, parts[i].size - at < 8 << 20 ? parts[i].size - at : 8 << 20);
            if (n <= 0) ok = 0;
            else at += (size_t)n;
        }
    if (f >= 0 && close(f)) ok = 0;
    return ok;
}
int bg3_translate(const char *bin, const char *to, int threads) {
    static const char *const names[3] = {"bg3", "libOsiris.so", "libBink2x64.so"};
    char fresh[600];
    File in[3] = {{0}}, parts[2] = {{0}};
    const uint64_t begin = os_monotonic_ns();
    int ok = snprintf(fresh, sizeof fresh, "%s.new", to) < (int)sizeof fresh;
    for (int i = 0; ok && i < 3; i++) ok = (in[i].data = read_file(bin, names[i], &in[i].size)) != NULL;
    const uint64_t start = os_monotonic_ns();
    const uintptr_t done = ok ? bg3_rt_translate(in, (size_t)threads, parts) : 0;
    const uint64_t end = os_monotonic_ns();
    for (int i = 0; i < 3; i++) free((void *)(uintptr_t)in[i].data);
    ok = done && write_file(fresh, parts);
    if (ok) {
        remove(to); // the console doesn't rename over a file that is there
        ok = !rename(fresh, to);
    } else remove(fresh);
    fprintf(stderr, "[translate] %s with %d threads: read in %.1f s, translated in %.1f, written in %.1f\n", ok ? "done" : "FAILED", threads,
            (double)(start - begin) / 1e9, (double)(end - start) / 1e9, (double)(os_monotonic_ns() - end) / 1e9);
    bg3_rt_translate_free(done);
    return ok ? 0 : -1;
}
