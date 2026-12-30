// The shapes for physics come from files that were written on another system, and PhysX converts them while a level is loaded: for each field of each object
// it looks up the class by its name, one string comparison after the other through the list of all classes. On the console that was a fifth of
// what GameThread computed in the slow part of loading Act 3: calculated 5.8 s (log 582).
//
//   BG3_QUICK_NAMES=1  remembers at which place of the list a name was found. The place counts only if the same name stands there now; otherwise the list is searched as before.
//   BG3_QUICK_NAMES=2  searches as well, and tells if the two differ.
//
// A list never has a name twice: PhysX adds a class only after it has looked for its name.
#include "quick_names.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __APPLE__
#define SYM(s) "_" s
#else
#define SYM(s) s
#endif

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, SLOTS = 4096, NAME = 0x18 /* in a class */, SIZE = 0x160 };
static const uint64_t GET_CLASS = 0x145663df0; // ConvX::getMetaClass(name, which of the two lists)
static _Atomic uint32_t g_place[SLOTS]; // read and written by several threads; what is read is checked before it is used
static int g_check;

static const char *name_of(const uint64_t *classes, uint64_t i) {
    const char *name;
    memcpy(&name, (const void *)(uintptr_t)(classes[i] + NAME), sizeof name);
    return name;
}
static uint64_t search(const uint64_t *classes, uint64_t n, const char *name) {
    uint64_t i = 0;
    while (i < n && strcmp(name_of(classes, i), name)) i++;
    return i;
}
__attribute__((used)) uint64_t bg3_names_find(const uint64_t *classes, uint64_t n, const char *name) { // n: it isn't there
    const uint64_t mixed = ((uint64_t)(uintptr_t)name ^ (uint64_t)(uintptr_t)classes << 7) * 0x9e3779b97f4a7c15ull;
    _Atomic uint32_t *const slot = &g_place[mixed >> 52];
    uint64_t i = atomic_load_explicit(slot, memory_order_relaxed);
    if (i >= n || strcmp(name_of(classes, i), name)) {
        i = search(classes, n, name);
        if (i < n) atomic_store_explicit(slot, (uint32_t)i, memory_order_relaxed);
    } else if (g_check && search(classes, n, name) != i) fprintf(stderr, "[names] %s stands twice in the list\n", name);
    return i;
}
// x15 the list, x14 how many (not 0), x3 the name; x12 gets the place. In the place of a call of strcmp, so that only what a function of the game has to keep is kept.
extern char bg3_names_hook[];
__asm__(".text\n.p2align 4\n.globl " SYM("bg3_names_hook") "\n" SYM("bg3_names_hook") ":\n"
        "stp x3, x4, [sp, #-64]!\n stp x5, x13, [sp, #16]\n stp x14, x15, [sp, #32]\n str x30, [sp, #48]\n"
        "mov x0, x15\n mov x1, x14\n mov x2, x3\n bl " SYM("bg3_names_find") "\n mov x12, x0\n"
        "ldr x30, [sp, #48]\n ldp x14, x15, [sp, #32]\n ldp x5, x13, [sp, #16]\n ldp x3, x4, [sp], #64\n ret\n");

int bg3_quick_names_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size) {
    const char *e = getenv("BG3_QUICK_NAMES");
    if (!e || !atoi(e)) return 0;
    g_check = atoi(e) == 2;
    // The two loops, one for each list: where each begins, and the jumps to "found" and "not there" from the new instructions
    static const struct { uint32_t at, none, found; } loop[2] = {{0x38, 0x540004c0 /* b.eq, +0xdc */, 0x1400000b /* b, +0x78 */}, {0xa0, 0x54000180 /* b.eq, +0xdc */, 0x14000011 /* b, +0xf8 */}};
    static const uint32_t before[4] = {0x5280000c /* mov w12, #0 */, 0xf86c79ed /* ldr x13, [x15, x12, lsl #3] */, 0xaa0303e6 /* mov x6, x3 */, 0xf9400da7 /* ldr x7, [x13, #0x18] */},
                          after[4] = {0x9100058c /* add x12, x12, #1 */, 0xeb0c01df /* cmp x14, x12 */, 0x54fffe61 /* b.ne, the next */, 0};
    static const uint32_t none[1] = {0x52800000 /* mov w0, #0 */}, found[2] = {0xaa0d03e0 /* mov x0, x13 */, 0xf94009ad /* ldr x13, [x13, #0x10] */};
    const Fn *f = (const Fn *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != GET_CLASS) i++;
    uint8_t *const c = i < fns && (uint64_t)f[i].off + SIZE <= code_size ? code + f[i].off : NULL;
    int fits = c && !((uintptr_t)c & 7) && !memcmp(c + 0xdc, none, sizeof none) && !memcmp(c + 0x78, found, sizeof found) && !memcmp(c + 0xf8, found, sizeof found);
    for (int k = 0; fits && k < 2; k++) fits = !memcmp(c + loop[k].at, before, sizeof before) && !memcmp(c + loop[k].at + 0x30, after, 12);
    if (!fits) {
        fprintf(stderr, "[names] the function isn't what was expected; it stays as it was\n");
        return 0;
    }
    const uint64_t to = (uint64_t)(uintptr_t)bg3_names_hook;
    for (int k = 0; k < 2; k++) {
        const uint32_t now[6] = {0x580000d0 /* ldr x16, 24 bytes on */, 0xd63f0200 /* blr x16 */, 0xeb0e019f /* cmp x12, x14 */, loop[k].none, 0xf86c79ed /* ldr x13, [x15, x12, lsl #3] */, loop[k].found};
        memcpy(c + loop[k].at, now, sizeof now), memcpy(c + loop[k].at + 24, &to, 8);
    }
    return 2;
}
