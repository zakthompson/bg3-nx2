// Looking up a class by its name: the game's own instructions, with strcmp called as it does, give the same class as the replaced ones, for both lists, for names that are there and that aren't,
// and when another list stands at the same address.
#include "../platform/os/os.h"
#include "../runtime/src/quick_names.c"
#include <assert.h>

typedef struct Class { uint64_t rest[2]; struct Class *master; const char *name; } Class;
typedef struct { uint64_t rest[4]; Class **classes; uint32_t n; } List;
typedef struct { uint64_t rest; List *list[2]; } Both;
_Static_assert(offsetof(Class, name) == NAME && offsetof(List, classes) == 0x20 && offsetof(List, n) == 0x28, "as in the game");
typedef Class *(*Get)(const Both *, const char *, uint32_t which);
static const uint32_t game[0x110 / 4] = {
    0xa9bf7bfd, 0xa9bf3c8e, 0xa9bf348c, 0xf81f8c83, 0xaa0603e3, 0x7100085f, 0x540003a0, 0x7100045f, 0x540005e1, 0xf94004e0, 0xb940280e, 0xea0e01df, 0x54000560, 0xf940100f,
    0x5280000c, 0xf86c79ed, 0xaa0303e6, 0xf9400da7, 0xd503201f, 0xd503201f, 0x940000af /* bl, to the comparison at +0x30c */, 0xd503201f, 0xd503201f, 0xd503201f, 0x6a00001f, 0x540000a0, 0x9100058c, 0xeb0c01df, 0x54fffe61, 0x1400001a,
    0xaa0d03e0, 0xf94009ad, 0xea0d01bf, 0x54ffffa1, 0x14000016, 0xf94008e0, 0xb940280e, 0xea0e01df, 0x54000220, 0xf940100f,
    0x5280000c, 0xf86c79ed, 0xaa0303e6, 0xf9400da7, 0xd503201f, 0xd503201f, 0x94000095 /* bl, the same */, 0xd503201f, 0xd503201f, 0xd503201f, 0x6a00001f, 0x54000160, 0x9100058c, 0xeb0c01df, 0x54fffe61,
    0x52800000, 0xa8c13083, 0xa8c1388d, 0xa8c1408f, 0x52800011, 0xa8c17bfd, 0xd65f03c0, 0xaa0d03e0, 0xf94009ad, 0xea0d01bf, 0x54ffffa1, 0x17fffff6};
// Called as C would: puts the arguments where the game has them, a stack of its own into x4, and an address to go back to on it.
static const uint32_t in[] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xaa0003e7 /* mov x7, x0 */, 0xaa0103e6 /* mov x6, x1 */, 0xd10803e4 /* sub x4, sp, #512 */, 0xd11003ff /* sub sp, sp, #1024 */,
                              0xf81f8c9f /* str xzr, [x4, #-8]! */, 0x94000000 /* bl, to the function */, 0x911003ff /* add sp, sp, #1024 */, 0xa8c17bfd, 0xd65f03c0};
// x7 and x6 are the strings; the result goes to x0. Spoils what the game's strcmp may spoil.
static const uint32_t compare[] = {0x394000e0 /* ldrb w0, [x7] */, 0x394000c1 /* ldrb w1, [x6] */, 0x910004e7, 0x910004c6, 0x6b010000 /* subs w0, w0, w1 */, 0x54000041 /* b.ne, ret */, 0x35ffff41 /* cbnz w1, again */, 0xd65f03c0};
int main(void) {
    enum { ROOM = 0x4000, FROM = 0x100, IN = 0x40, COMPARE = 0x100 + 0x30c, MOST = 200 };
    static uint8_t meta[HEADER + 2 * sizeof(Fn)];
    const Fn f[2] = {{1, 0, 0}, {GET_CLASS, FROM, 0}};
    memcpy(meta + HEADER, f, sizeof f);
    Get get[2];
    for (int k = 0; k < 2; k++) {
        OsCode code;
        assert(!os_code_alloc(&code, ROOM));
        uint8_t *const b = code.rw;
        uint32_t enter[sizeof in / 4];
        memcpy(enter, in, sizeof in), enter[6] |= (FROM - IN - 24) / 4;
        memcpy(b + IN, enter, sizeof enter), memcpy(b + COMPARE, compare, sizeof compare);
        if (k) unsetenv("BG3_QUICK_NAMES"), assert(!bg3_quick_names_code(meta, 2, b, ROOM)), setenv("BG3_QUICK_NAMES", "2", 1);
        if (k) assert(!bg3_quick_names_code(meta, 2, b, ROOM)); // not these instructions
        memcpy(b + FROM, game, sizeof game);
        if (k) assert(!bg3_quick_names_code(meta, 1, b, ROOM) && !bg3_quick_names_code(meta, 2, b, FROM + SIZE - 4) && !memcmp(b + FROM, game, sizeof game)); // no such function; it ends too early
        if (k) assert(bg3_quick_names_code(meta, 2, b, ROOM) == 2);
        assert(!os_code_seal(&code));
        get[k] = (Get)(uintptr_t)((uint8_t *)code.exec + IN);
    }
    static char names[2][MOST][24], asked[2][MOST][24];
    static Class classes[2][MOST];
    static Class *order[2][MOST];
    int n = 0;
    for (int round = 0; round < 40; round++) { // the lists stand at the same addresses in each round, with other names in another order
        List list[2];
        for (int l = 0; l < 2; l++) {
            list[l] = (List){.classes = order[l], .n = (uint32_t)(round == 5 ? 0 : 1 + (round * 37 + l * 11) % MOST)};
            for (int i = 0; i < MOST; i++) {
                const int as = (i * 7 + round * 13) % MOST;
                snprintf(names[l][as], 24, "Px%s%d", l ? "Kind" : "Class", i + round % 3), memcpy(asked[l][as], names[l][as], 24);
                order[l][i] = &classes[l][as], classes[l][as] = (Class){.name = names[l][as], .master = as % 5 == 1 ? &classes[l][as - 1] : NULL};
            }
        }
        const Both both = {.list = {&list[0], &list[1]}};
        for (int twice = 0; twice < 2; twice++) for (int l = 0; l < 2; l++) for (int i = 0; i < MOST; i++, n++) {
            Class *const was = get[0](&both, asked[l][i], (uint32_t)l + 1), *const is = get[1](&both, asked[l][i], (uint32_t)l + 1);
            assert(was == is && !get[1](&both, asked[!l][i], (uint32_t)l + 1) && !get[1](&both, asked[l][i], 3));
            if (was) assert(!strcmp(was->name, asked[l][i]) || !was->master);
        }
    }
    printf("ok, %d names\n", n);
}
