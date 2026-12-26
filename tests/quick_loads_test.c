// LDAR to LDAPR in translated code: only instructions, in every size, and they load the same.
#include "../runtime/src/quick_loads.c"
#include <assert.h>

int main(void) {
    enum { SIZE = 0x4000 };
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    uint32_t *w = (uint32_t *)(void *)code.rw;
    // ldr x9, +24 (the constant); each size from [x0]; the sum in x0
    static const uint32_t fn[] = {0x580000e9 /* ldr x9, +28 */, 0x08dffc01 /* ldarb w1, [x0] */, 0x48dffc02 /* ldarh w2, [x0] */, 0x88dffc03 /* ldar w3, [x0] */,
                                  0xc8dffc04 /* ldar x4, [x0] */, 0x1400000a, 0xd503201f, 0x88dffc03, 0xc8dffc04, /* two halves of the constant */
                                  0x3dc00000, 0x885ffc00 /* ldaxr */, 0xc89ffc00 /* stlr */, 0x88dfbc00, 0xd503201f, 0xd503201f,
                                  0x8b020020 /* add x0, x1, x2 */, 0x8b030000, 0x8b040000, 0x8b090000, 0xd65f03c0};
    memcpy(w, fn, sizeof fn);
    assert(!bg3_quick_loads_code(code.rw, SIZE) && !memcmp(w, fn, sizeof fn)); // not asked for
    setenv("BG3_QUICK_LOADS", "1", 1);
    assert(bg3_quick_loads_code(code.rw, SIZE) == 4);
    static const uint32_t want[4] = {0x38bfc001 /* ldaprb */, 0x78bfc002, 0xb8bfc003, 0xf8bfc004};
    assert(!memcmp(w + 1, want, 16) && w[0] == fn[0] && !memcmp(w + 5, fn + 5, sizeof fn - 20));
    assert(!bg3_quick_loads_code(code.rw, SIZE)); // nothing left
    assert(!os_code_seal(&code));
    const uint64_t v = 0x1122334455667788;
    const uint64_t got = ((uint64_t(*)(const uint64_t *))(uintptr_t)code.exec)(&v);
    assert(got == 0x88 + 0x7788 + 0x55667788ull + v + 0xc8dffc0488dffc03ull);
    puts("ok");
}
