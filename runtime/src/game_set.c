// For trying out what the game has no setting for: BG3_SET=<where>=<what>[,<where>=<what>…]
//   where: an address in the game without its base, in hex; each >offset follows the pointer there and adds the offset
//   what:  f<number> a float, b<number> a byte, i<number> a 32-bit integer; f?, b? or i? only logs what is there,
//          again every 300 frames when it has changed
// Example: 7d9df98>7c=f?,1b75318=f0.3,7d6b180>3c=b0
//
// With BG3_AB=set:<seconds> the changes come and go, with the old values in between; with set1/set2/…:<seconds> the first, the second …
// each by itself. What the game itself writes there
// meanwhile is lost, so this is for values that stay the same.
#include "game_set.h"
#include "vk_ab.h"
#include "../../platform/os/linux_api.h"
#include "../../platform/os/os.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uint64_t g_bg3_moved;
enum { MOST = 24, STEPS = 4 };
typedef struct {
    uint64_t step[STEPS];
    int steps, size, ask, saved, told; // told: 1 or 2, what the log says it is, changed or not
    char kind;
    uint32_t to, was;
} Set;
static Set g_set[MOST];
static int g_sets = -1;

static int parse(const char *s, Set *out) { // how many, or -1 - the number of the bad one
    int n = 0;
    while (*s && n < MOST) {
        Set *e = &out[n];
        char *end;
        memset(e, 0, sizeof *e);
        do {
            if (e->steps == STEPS) return -1 - n;
            e->step[e->steps++] = strtoull(s, &end, 16);
            if (end == s) return -1 - n;
            s = end;
        } while (*s++ == '>');
        if (s[-1] != '=' || !strchr("fbi", *s) || !*s) return -1 - n;
        e->kind = *s++, e->size = e->kind == 'b' ? 1 : 4;
        if (*s == '?') e->ask = 1, s++;
        else {
            if (e->kind == 'f') {
                const float f = strtof(s, &end);
                memcpy(&e->to, &f, 4);
            } else e->to = (uint32_t)strtol(s, &end, 0);
            if (end == s) return -1 - n;
            s = end;
        }
        n++;
        if (*s == ',') s++;
        else if (*s) return -n;
    }
    return n;
}
static uint8_t *place(const Set *e) {
    uint64_t p = 0x140000000 + g_bg3_moved + e->step[0];
    for (int i = 1; i < e->steps; i++) {
        p = *(volatile uint64_t *)(uintptr_t)p;
        if (p < 0x10000 || p >> 47) return NULL; // no object there yet; some hold -1 until then
        p += e->step[i];
    }
    return (uint8_t *)(uintptr_t)p;
}
static void show(const Set *e, const char *text, uint32_t v) {
    float f;
    memcpy(&f, &v, 4);
    fprintf(stderr, "[set] %.2f s: %llx", (double)os_monotonic_ns() / 1e9, (unsigned long long)e->step[0]);
    for (int i = 1; i < e->steps; i++) fprintf(stderr, ">%llx", (unsigned long long)e->step[i]);
    if (e->kind == 'f') fprintf(stderr, "%s%g\n", text, (double)f);
    else fprintf(stderr, "%s%u\n", text, v);
}
void bg3_game_set_frame(void) {
    static unsigned frame;
    if (g_sets < 0) {
        const char *s = getenv("BG3_SET");
        g_sets = s ? parse(s, g_set) : 0;
        if (g_sets < 0) fprintf(stderr, "[set] can't read number %d of BG3_SET\n", -g_sets), g_sets = 0;
    }
    if (!g_sets) return;
    const int all_off = bg3_ab_off("set");
    frame++;
    for (int i = 0; i < g_sets; i++) {
        Set *e = &g_set[i];
        uint8_t *p = place(e);
        uint32_t v = 0;
        if (!p) continue;
        memcpy(&v, p, (size_t)e->size);
        if (!e->saved) {
            e->was = v, e->saved = 1;
            show(e, e->ask ? " is " : " was ", v);
            if (e->steps == 1 && !e->ask) lx_mprotect((void *)((uintptr_t)p & ~(uintptr_t)0x3fff), 0x4000, 3); // the game's constants may be read-only
        }
        if (e->ask) {
            if (frame % 300 == 0 && v != e->was) e->was = v, show(e, " is ", v);
            continue;
        }
        char name[8];
        snprintf(name, sizeof name, "set%d", i + 1);
        const int off = all_off || bg3_ab_off(name);
        const uint32_t want = off ? e->was : e->to;
        if (v != want) memcpy(p, &want, (size_t)e->size);
        if (off + 1 != e->told) e->told = off + 1, show(e, off ? " back to " : " set to ", want);
    }
}
