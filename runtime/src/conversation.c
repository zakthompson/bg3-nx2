// Whether a conversation or a scene has the camera, and which figures are the party's.
//
// The game keeps lists of all things that have certain parts, one for each question that its systems ask. A list is found by its number, and that
// at an address of its own. This counts such lists in every frame, at the start of ecl::TimelineCameraSystem (1421e7010), when nobody changes them.
//
// Scenes with cameras of their own are there while a conversation or a cutscene runs, and in the main menu, which has no party. But also in a battle,
// for all of its time: the end battle has two. So it doesn't count while the character that is being steered is in combat.
//
//   BG3_SCENE_FPS=<rate>  with BG3_FPS_CAP below 60: so many pictures per second in conversations and cutscenes, in handheld mode. Close-ups cost the
//                         graphics chip 31 to 40 ms at 480p: too much for 30, enough for 24, the rate of films. Docked the chip is faster, so
//                         there it stays as it is.
//   BG3_QUERIES=<address>[,<address>…]   to find out what follows what: logs how many things are in these lists, whenever that changes.
//                                        Addresses of the numbers, in hex, without the game's base.
#include "conversation.h"
#include "corners.h"
#include "keep.h"
#include "../../platform/os/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint64_t va; uint32_t off, tag; } Fn; // nxi.rs: FnEntry
enum { HEADER = 64, MOST = 24 };
static const uint64_t SYSTEM = 0x1421e7010; // (rdi: the system, rsi: the world)
static const uint32_t start[4] = {0xa9bf7bfd /* stp x29, x30, [sp, #-16]! */, 0xa9bf148f /* stp x15, x5, [x4, #-16]! */, 0xa9bf388d /* stp x13, x14 */, 0xa9bf3083 /* stp x3, x12 */};
uint64_t bg3_conversation_go_on;
extern char bg3_conversation_hook[];
static uint64_t g_moved;
static struct { uint32_t at; int was; } g_ask[MOST];
static int g_asks;
static const uint32_t CAMERAS = 0x7c385f0 /* what has a SceneCameraBehavior */, PARTY = 0x7c253b8 /* members of the party, with the state of their dialogue */,
                      FIGHTING = 0x7c33930 /* the character that is being steered, in combat */;
static const uint64_t LINGER = 500000000; // one scene may follow the other; ns
static int g_fps;
static uint64_t g_until; // so long it counts as a conversation
enum { PARTY_MOST = 16 };
static uint64_t g_party[PARTY_MOST]; // the members' figures, 0: none
static const uint64_t VISUAL = 0x147d5e3f8; // where the kind of ls::VisualComponent is: a figure and 8 bytes more
extern int bg3_render_docked; // render_size.c

__asm__(".text\n.p2align 4\n.globl " SYM("bg3_conversation_hook") "\n" SYM("bg3_conversation_hook") ":\n"
        KEEP "mov x0, x6\n bl " SYM("bg3_conversation_look") "\n" BRING_BACK
        "stp x29, x30, [sp, #-16]!\n stp x15, x5, [x4, #-16]!\n stp x13, x14, [x4, #-16]!\n stp x3, x12, [x4, #-16]!\n"
        LOAD("x16", "bg3_conversation_go_on") "br x16\n");

static uint64_t at64(uint64_t p) { uint64_t v; memcpy(&v, (const void *)(uintptr_t)p, 8); return v; }
static uint32_t at32(uint64_t p) { uint32_t v; memcpy(&v, (const void *)(uintptr_t)p, 4); return v; }
// How many things are in the list whose number is at `number`; -1: there is no such list
static int count(uint64_t world, uint64_t number) {
    const uint64_t lists = at64(world + 0x198);
    const int32_t i = (int32_t)at32(number);
    if (!lists || i < 0) return -1;
    const uint64_t list = lists + (uint64_t)i * 0x58, of = at64(list + 0x30);
    const uint32_t n = at32(list + 0x2c);
    int all = 0;
    for (uint32_t k = 0; of && k < n; k++) all += (int)at32(at64(of + k * 0x40ull + 0x30) + 0x1ec);
    return all;
}
// The figure of a thing: things with the same components lie together in `some`, which has a table from kinds to places, and there a page of components
static uint64_t figure(uint64_t some, uint32_t place, uint16_t kind) {
    const uint64_t kinds = at64(some + 0x1a0), slots = at64(some + 0x1b0), pages = at64(some + 0x138);
    uint32_t i = 0;
    for (uint16_t is = 0; i < at32(some + 0x19c); i++) if (memcpy(&is, (const void *)(uintptr_t)(kinds + i * 2ull), 2), is == kind) break;
    if (i == at32(some + 0x19c) || !pages) return 0;
    const uint64_t page = at64(pages + (place & 0xffff) * 8ull), of = page ? at64(page + *(const uint8_t *)(uintptr_t)(slots + i) * 16ull) : 0;
    return of ? at64(of + (place >> 16) * 16ull) : 0;
}
static int party(uint64_t world, uint64_t *to) { // the figures of the things in the party's list
    const uint64_t lists = at64(world + 0x198);
    const int32_t i = (int32_t)at32(0x140000000 + g_moved + PARTY);
    if (!lists || i < 0) return 0;
    const uint64_t list = lists + (uint64_t)i * 0x58, of = at64(list + 0x30);
    const uint32_t n = at32(list + 0x2c);
    const uint16_t kind = at32(VISUAL + g_moved) & 0x7fff;
    int all = 0;
    for (uint32_t k = 0; of && k < n; k++) {
        const uint64_t some = at64(of + k * 0x40ull + 0x30), places = at64(some + 0x1f0);
        for (uint32_t j = 0; places && j < at32(some + 0x1ec) && all < PARTY_MOST; j++) to[all++] = figure(some, at32(places + j * 4ull), kind);
    }
    return all;
}
int bg3_party_has(const void *who) {
    for (int i = 0; who && i < PARTY_MOST; i++) if (__atomic_load_n(&g_party[i], __ATOMIC_RELAXED) == (uint64_t)(uintptr_t)who) return 1;
    return 0;
}
int bg3_conversation_on(void) { return os_monotonic_ns() < __atomic_load_n(&g_until, __ATOMIC_RELAXED); }
int bg3_conversation_rate(int cap) {
    if (!g_fps || cap <= g_fps || cap >= 60 || __atomic_load_n(&bg3_render_docked, __ATOMIC_RELAXED)) return cap;
    return bg3_conversation_on() ? g_fps : cap;
}
__attribute__((used)) void bg3_conversation_look(uint64_t world) {
    if (count(world, 0x140000000 + g_moved + CAMERAS) > 0 && count(world, 0x140000000 + g_moved + PARTY) > 0 &&
        count(world, 0x140000000 + g_moved + FIGHTING) <= 0)
        __atomic_store_n(&g_until, os_monotonic_ns() + LINGER, __ATOMIC_RELAXED);
    uint64_t now[PARTY_MOST] = {0};
    party(world, now);
    for (int i = 0; i < PARTY_MOST; i++) if (g_party[i] != now[i]) __atomic_store_n(&g_party[i], now[i], __ATOMIC_RELAXED);
    char text[400];
    int n = 0;
    for (int i = 0; i < g_asks; i++) {
        const int now = count(world, 0x140000000 + g_moved + g_ask[i].at);
        if (now != g_ask[i].was) n += snprintf(text + n, sizeof text - (size_t)n, " %x: %d->%d", g_ask[i].at, g_ask[i].was, now);
        g_ask[i].was = now;
    }
    if (n) fprintf(stderr, "[query] %.2f s:%s\n", (double)os_monotonic_ns() / 1e9, text);
}
int bg3_conversation_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at, uint64_t moved) {
    const char *e = getenv("BG3_QUERIES");
    for (char *end; e && *e && g_asks < MOST; e = *end == ',' ? end + 1 : NULL) {
        g_ask[g_asks].at = (uint32_t)strtoul(e, &end, 16), g_ask[g_asks].was = -2;
        if (end == e) break;
        g_asks++;
    }
    const char *fps = getenv("BG3_SCENE_FPS");
    g_fps = fps && atoi(fps) >= 15 ? atoi(fps) : 0;
    if (!g_asks && !g_fps && !bg3_corners_wanted() && !getenv("BG3_PEOPLE_RATE") && !getenv("BG3_CLOTH_RATE")) return 0;
    const Fn *f = (const Fn *)(meta + HEADER);
    uint32_t i = 0;
    while (i < fns && f[i].va != SYSTEM) i++;
    if (i == fns || (uint64_t)f[i].off + 16 > code_size || memcmp(code + f[i].off, start, sizeof start)) {
        fprintf(stderr, "[conversation] the system isn't what was expected; it stays as it was\n");
        return 0;
    }
    g_moved = moved, bg3_conversation_go_on = runs_at + f[i].off + 16;
    const uint32_t jump[2] = {0x58000050 /* ldr x16, the next but one */, 0xd61f0200 /* br x16 */};
    const uint64_t to = (uint64_t)(uintptr_t)bg3_conversation_hook;
    memcpy(code + f[i].off, jump, 8), memcpy(code + f[i].off + 8, &to, 8);
    return 1;
}
