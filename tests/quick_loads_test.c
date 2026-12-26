// LDAR to LDAPR in translated code: only instructions, in every size, and they load the same.
#include "../runtime/src/quick_loads.c"
#include <assert.h>

int main(void) {
    enum { SIZE = 0x4000 };
    static uint8_t meta[HEADER + 3 * sizeof(Fn)];
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    uint32_t *w = (uint32_t *)(void *)code.rw;
    // ldr x9, +24 (the constant); each size from [x0]; the sum in x0
    static const uint32_t fn[] = {0x580000e9 /* ldr x9, +28 */, 0x08dffc01 /* ldarb w1, [x0] */, 0x48dffc02 /* ldarh w2, [x0] */, 0x88dffc03 /* ldar w3, [x0] */,
                                  0xc8dffc04 /* ldar x4, [x0] */, 0x1400000a, 0xd503201f, 0x88dffc03, 0xc8dffc04, /* two halves of the constant */
                                  0x3dc00000, 0x885ffc00 /* ldaxr */, 0xc89ffc00 /* stlr */, 0x88dfbc00, 0xd503201f, 0xd503201f,
                                  0x8b020020 /* add x0, x1, x2 */, 0x8b030000, 0x8b040000, 0x8b090000, 0xd65f03c0};
    memcpy(w, fn, sizeof fn);
    assert(!bg3_quick_loads_code(meta, 1, code.rw, SIZE) && !memcmp(w, fn, sizeof fn)); // not asked for
    setenv("BG3_QUICK_LOADS", "1", 1);
    assert(bg3_quick_loads_code(meta, 1, code.rw, SIZE) == 4);
    static const uint32_t want[4] = {0x38bfc001 /* ldaprb */, 0x78bfc002, 0xb8bfc003, 0xf8bfc004};
    assert(!memcmp(w + 1, want, 16) && w[0] == fn[0] && !memcmp(w + 5, fn + 5, sizeof fn - 20));
    assert(!bg3_quick_loads_code(meta, 1, code.rw, SIZE)); // nothing left
    assert(!os_code_seal(&code));
    const uint64_t v = 0x1122334455667788;
    const uint64_t got = ((uint64_t(*)(const uint64_t *))(uintptr_t)code.exec)(&v);
    assert(got == 0x88 + 0x7788 + 0x55667788ull + v + 0xc8dffc0488dffc03ull);

    // Level 2: a small function, a large one with a CASAL in it, a small one.
    enum { FROM = 0x100, SYNC = 0x1000, TO = 0x2800, ALL = 0x3000 };
    static uint32_t big[ALL / 4], was[ALL / 4];
    const Fn f[3] = {{1, 0, 0}, {2, FROM, 0}, {3, TO, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    for (int i = 0; i < ALL / 4; i++) big[i] = i % 2 ? 0xc8dffc41 /* ldar x1, [x2] */ : 0x089ffca3 /* stlrb w3, [x5] */;
    big[SYNC / 4] = 0xc8e1fc02 /* casal */, big[(TO - 8) / 4] = 0x5800002a /* ldr x10, +4 */;
    memcpy(was, big, sizeof big);
    setenv("BG3_QUICK_LOADS", "2", 1);
    assert(bg3_quick_loads_code(meta, 3, (uint8_t *)big, sizeof big));
    for (int i = 0; i < ALL / 4; i++) {
        const int at = i * 4, load = i % 2, inside = at >= FROM && at < TO && abs(at - SYNC) > 1024;
        if (at == SYNC || at == TO - 8 || at == TO - 4 || at == TO) assert(big[i] == was[i]); // others, and the constant
        else assert(big[i] == (inside ? load ? 0xf9400041 /* ldr x1, [x2] */ : 0x390000a3 /* strb w3, [x5] */ : load ? 0xf8bfc041 /* ldapr */ : was[i]));
    }

    // Unaligned addresses: only the translator's own way, not a store's, not one without the jump, not a constant.
    static const uint32_t ways[] = {0xd5033bbf, 0xf9400386 /* ldr x6, [x28] */, 0xd5033bbf, 0x14000003, 0xd5033bbf, 0xb9000386 /* str w6, [x28] */, 0xd5033bbf, 0x14000003,
                                    0xd5033bbf, 0x79400386 /* ldrh */, 0xd5033bbf, 0xd65f03c0, 0xd5033bbf, 0xf9400786 /* ldr x6, [x28, #8] */, 0xd5033bbf, 0x14000003,
                                    0x5800002a /* ldr x10, +4 */, 0xd5033bbf, 0xb9400386, 0xd5033bbf, 0x14000003, 0xd503201f};
    uint32_t now[sizeof ways / 4];
    memcpy(now, ways, sizeof ways), setenv("BG3_QUICK_LOADS", "1", 1);
    assert(bg3_quick_loads_code(meta, 0, (uint8_t *)now, sizeof now) == 1);
    assert(now[0] == 0xd503201f && now[1] == ways[1] && now[2] == 0xd50339bf && !memcmp(now + 3, ways + 3, sizeof ways - 12));
    puts("ok");
}
