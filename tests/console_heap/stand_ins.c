// What libounce's malloc.o needs from the rest of the library, for one thread; for tests/console_heap_test.c.
#include <stddef.h>
#include <stdint.h>
typedef unsigned long u64;
extern char __tdata_start[], __tdata_end[], __tbss_end[];
static char tls[65536] __attribute__((aligned(64)));
char *fake_heap_start, *fake_heap_end;
void *__aarch64_read_tp(void) { return tls; }
static int err; int *__errno(void) { return &err; }
static char reent[4096]; void *__getreent(void) { return reent; }
void *memcpy(void *d, const void *s, size_t n) { char *a = d; const char *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, size_t n) { char *a = d; while (n >= 16) { __asm__ volatile("stp %x1,%x1,[%0]" :: "r"(a), "r"((u64)(unsigned char)c * 0x0101010101010101ul) : "memory"); a += 16; n -= 16; } while (n--) *a++ = c; return d; }
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
void (*g_put)(const char *);
int fputs(const char *s, void *f) { (void)f; g_put(s); return 0; }
int svcOutputDebugString(const char *s, u64 n) { (void)n; g_put(s); return 0; }
int fputc(int c, void *f) { (void)c, (void)f; return c; }
size_t fwrite(const void *p, size_t a, size_t b, void *f) { (void)p, (void)a, (void)f; return b; }
void *fopen(const char *a, const char *b) { (void)a, (void)b; return 0; }
int fclose(void *f) { (void)f; return 0; }
char *getenv(const char *n) { (void)n; return 0; }
long strtol(const char *s, char **e, int b) { (void)b; if (e) *e = (char *)s; return 0; }
long pathconf(const char *p, int n) { (void)p, (void)n; return -1; }
char *realpath(const char *p, char *r) { (void)p, (void)r; return 0; }
void abort(void) { g_put("ABORT\n"); __builtin_trap(); }
void mutexLock(void *m) { (void)m; } void mutexUnlock(void *m) { (void)m; }
int pthread_mutex_lock(void *m) { (void)m; return 0; } int pthread_mutex_unlock(void *m) { (void)m; return 0; }
int pthread_mutex_trylock(void *m) { (void)m; return 0; } int pthread_mutex_destroy(void *m) { (void)m; return 0; }
int pthread_key_create(unsigned *k, void *d) { (void)d; *k = 1; return 0; } int pthread_setspecific(unsigned k, const void *v) { (void)k, (void)v; return 0; }
int svcGetInfo(u64 *out, unsigned a, unsigned b, u64 c) { (void)a, (void)b, (void)c; *out = 0x1234567; return 0; }
void svcSleepThread(long n) { (void)n; }
extern void (*__init_array_start[])(void), (*__init_array_end[])(void);
void _mallocInitialize(void);
void *malloc(size_t); void free(void *); void *memalign(size_t, size_t); size_t malloc_usable_size(void *); u64 heapGetFreeSize(void), heapGetTotalSize(void);
void start(void (*put)(const char *), char *heap, size_t size) {
    g_put = put, fake_heap_start = heap, fake_heap_end = heap + size;
    memcpy(tls + 16, __tdata_start, __tdata_end - __tdata_start);
    _mallocInitialize();
    for (void (**f)(void) = __init_array_start; f < __init_array_end; f++) (*f)();
}
__attribute__((section(".table"), used)) void *const table[] = {start, malloc, free, memalign, heapGetFreeSize};
