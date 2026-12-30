// Taking a line apart into words: a stand-in with the instructions around the game's memset, and which bytes are zero afterwards.
#include "../platform/os/os.h"
#include "../runtime/src/quick_words.c"
#include <assert.h>

int main(void) {
    enum { SIZE = 0x4000, FROM = 0x100, ALL = 0x21100, EDGE = 64 };
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{1, 0, 0}, {TAKE_APART, FROM, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    OsCode code;
    assert(!os_code_alloc(&code, SIZE));
    uint32_t *w = (uint32_t *)(void *)((uint8_t *)code.rw + FROM);
    static const uint32_t start[] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xaa0003e7 /* mov x7, x0 */}, middle[] = {0x910020e7, 0x52822002, 0x72a00042, 0x52800006, 0xaa0103ef},
                          rest[] = {0xeb16021f /* cmp x16, x22 */, 0xd4200000 /* brk: the game's way when the check fails */, 0xaa0f03e0 /* mov x0, x15 */, 0xa8c17bfd /* ldp x29, x30, [sp], #16 */, 0xd65f03c0};
    for (int i = 0; i < 64; i++) w[i] = 0xd503201f; // nop
    memcpy(w, start, sizeof start), memcpy(w + AT / 4, middle, sizeof middle);
    assert(!bg3_quick_words_code(meta, 2, code.rw, SIZE)); // not asked for
    setenv("BG3_QUICK_WORDS", "1", 1);
    assert(!bg3_quick_words_code(meta, 2, code.rw, SIZE) && w[CALL / 4] == 0xd503201f); // the check behind the call is missing
    memcpy(w + (BEHIND - 8) / 4, rest, sizeof rest);
    assert(!bg3_quick_words_code(meta, 1, code.rw, SIZE) && !bg3_quick_words_code(meta, 2, code.rw, FROM + BEHIND - 4)); // no such function; it ends too early
    assert(bg3_quick_words_code(meta, 2, code.rw, SIZE) == 1);
    assert(!bg3_quick_words_code(meta, 2, code.rw, SIZE) || w[CALL / 4] == 0x58000070);
    assert(!os_code_seal(&code));

    static uint8_t object[8 + ALL + EDGE] __attribute__((aligned(16)));
    memset(object, 0xaa, sizeof object);
    // Called as C would: x15 gets what was in x1.
    const uint64_t got = ((uint64_t(*)(uint8_t *, uint64_t))((uintptr_t)code.exec + FROM))(object, 0x1234567890);
    assert(got == 0x1234567890);
    for (int i = 0; i < 8; i++) assert(object[i] == 0xaa);
    for (int i = 0; i < EDGE; i++) assert(object[8 + ALL + i] == 0xaa);
    for (int i = 0; i < ALL; i++) assert(object[8 + i] == (i >= WORDS * WORD || i % WORD < 64 ? 0 : 0xaa));
    puts("ok");
}
