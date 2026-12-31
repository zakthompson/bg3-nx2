// For tests: tells the game's story engine (libOsiris) to do something, as the game's own scripts do. So a test can reach every level and get through
// every fight without hours of walking.
//
//   BG3_STORY=<file>  looks every half second whether the file is there, carries out its lines and deletes it. Off without this. Lines:
//     SetImmortal($host, 1)        a call of the game, with numbers and names as in its scripts
//     ? GetPosition($host,,,)      a question; empty places are answers. It is asked for a call that isn't known as one, too
//     PROC_Something("a", 2)       a procedure of the story
//     wait <seconds>               what comes after it is done that much later
//     press                        what comes after it is done when the left stick is pressed (for films: a scene on cue)
//     find <text>                  logs the names that contain the text, with the kinds of their arguments (1 whole number, 2 long, 3 fraction, others text)
//   $host is the player's character. The file is only taken while the world runs, so it may lie there before the game starts (on the
//   console no file can be brought while the game runs).
//
// The game calls COsiris::Event on its server's thread whenever something has happened. This stands before it, so the lines are carried out where
// the story's own calls are.
#define _GNU_SOURCE // strcasestr
#include "story.h"
#include "load_state.h"
#include "../include/bg3_cpu.h"
#include "../../platform/os/os.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define EVENT "_ZN7COsiris5EventEjP16COsiArgumentDesc"
// From the start of the library
enum { EVENT_AT = 0x8ea40, DIV_AT = 0x114ef0 /* makes a number, call, question */, FUNCTIONS = 0x119d50, NODES = 0x119eb8, TYPES = 0x1127a0, ADD_ARGS = 0x7aa20, END_ARGS = 0x63ba0 };
enum { BUCKETS = 1022, ARGS = 24, QUESTION = 2, CALL = 3, PROCEDURE = 5 };
typedef struct Arg { struct Arg *next; union { int32_t i; int64_t l; float f; const char *s; } v; uint16_t type; uint8_t owned, pad[5]; } Arg; // COsiArgumentDesc
_Static_assert(sizeof(Arg) == 24, "24 bytes");
typedef struct { const uint8_t *def; const char *name; uint32_t kind, count; uint16_t type[ARGS]; } Fn;
static const char *g_file;
static uint64_t g_osiris; // where the library lies

#define AT(type, p, off) (*(type const *)((const uint8_t *)(p) + (off)))
static Fn fn_of(const uint8_t *def) {
    Fn f = {.def = def, .kind = AT(uint32_t, def, 0x24)};
    const uint8_t *sig = AT(const uint8_t *, def, 0x18), *list = sig ? AT(const uint8_t *, sig, 0x10) : NULL;
    f.name = sig ? AT(const char *, sig, 8) : NULL;
    if (list) for (const uint8_t *e = AT(const uint8_t *, list, 0x10); e != list + 8 && f.count < ARGS; e = AT(const uint8_t *, e, 8)) f.type[f.count++] = AT(uint16_t, e, 0x10);
    return f;
}
static unsigned walk(const uint8_t *node, int (*see)(const Fn *, void *), void *to) { // the tree of one bucket
    unsigned n = 0;
    for (; node; node = AT(const uint8_t *, node, 8)) {
        n += walk(AT(const uint8_t *, node, 0), see, to);
        const uint8_t *def = AT(const uint8_t *, node, 0x38);
        if (def) { const Fn f = fn_of(def); if (f.name) n += see(&f, to); }
    }
    return n;
}
static unsigned all(int (*see)(const Fn *, void *), void *to) {
    const uint8_t *t = *(const uint8_t **)(uintptr_t)(g_osiris + FUNCTIONS);
    unsigned n = 0;
    for (int i = 0; t && i < BUCKETS; i++) n += walk(AT(const uint8_t *, t, i * 24 + 8), see, to);
    return n;
}
static int base_type(uint16_t t) { // the types with names of their own (characters, items …) are texts or numbers in the end
    const uint8_t *db = *(const uint8_t **)(uintptr_t)(g_osiris + TYPES);
    if (!db) return t;
    const uint32_t *from = AT(const uint32_t *, db, 0x5ff0), *end = AT(const uint32_t *, db, 0x5ff8);
    for (int i = 0; i < 8 && t > 5 && t != 0x7f && from && t < end - from && from[t] >> 16; i++) t = (uint16_t)(from[t] >> 16);
    return t;
}

static int tell(const Fn *f, void *text) {
    static const char *const kind[] = {"?", "event", "question", "call", "database", "procedure", "own question", "own call", "question of the story"};
    if (!strcasestr(f->name, text)) return 0;
    char b[200]; int n = 0;
    for (uint32_t i = 0; i < f->count && n < 180; i++) n += snprintf(b + n, sizeof b - n, "%s%d", i ? ", " : "", base_type(f->type[i]));
    b[n] = 0;
    fprintf(stderr, "[story] %s %s(%s)\n", f->kind < 9 ? kind[f->kind] : "?", f->name, b);
    return 1;
}
typedef struct { const char *name; uint32_t count; int kind; Fn found; } Wanted;
static int is_it(const Fn *f, void *p) {
    Wanted *w = p;
    if (f->count != w->count || strcasecmp(f->name, w->name) || (w->kind ? f->kind != (uint32_t)w->kind : f->kind != CALL && f->kind != QUESTION && f->kind != PROCEDURE)) return 0;
    w->found = *f;
    return 1;
}

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    for (size_t n = strlen(s); n && isspace((unsigned char)s[n - 1]); n--) s[n - 1] = 0;
    return s;
}
static uint64_t run(SeCpu *c, const Fn *f, Arg *a) {
    const uint64_t *div = (const uint64_t *)(uintptr_t)(g_osiris + DIV_AT);
    Arg *first = f->count ? a : NULL;
    if (f->kind == PROCEDURE) { // these are nodes of the story's own net; Event does the same with its own
        const uint32_t node = AT(uint32_t, f->def, 0x20);
        const uint8_t *nodes = *(const uint8_t **)(uintptr_t)(g_osiris + NODES);
        if (!node || !nodes || node > AT(uint32_t, nodes, 0)) return 0;
        const uint64_t obj = AT(const uint64_t *, nodes, 8)[node - 1];
        uint64_t list[4];
        bg3_call_guest(c, g_osiris + ADD_ARGS, (uint64_t)(uintptr_t)list, (uint64_t)(uintptr_t)first, 0, 0, 0, 0);
        bg3_call_guest(c, *(uint64_t *)(uintptr_t)(*(uint64_t *)(uintptr_t)obj + 0x68), obj, (uint64_t)(uintptr_t)list, 0, 0, 0, 0);
        bg3_call_guest(c, g_osiris + END_ARGS, (uint64_t)(uintptr_t)list, 0, 0, 0, 0, 0);
        return 1;
    }
    uint64_t id = AT(uint32_t, f->def, 0x38);
    if (!id) id = (uint32_t)bg3_call_guest(c, div[0], AT(uint32_t, f->def, 0x28), AT(uint32_t, f->def, 0x2c), AT(uint32_t, f->def, 0x30), AT(uint32_t, f->def, 0x34), 0, 0);
    return bg3_call_guest(c, div[f->kind == CALL ? 1 : 2], id, (uint64_t)(uintptr_t)first, 0, 0, 0, 0) & 0xff;
}
static const char *host(SeCpu *c) {
    static char name[128];
    Wanted w = {.name = "GetHostCharacter", .count = 1, .kind = QUESTION};
    if (!all(is_it, &w)) return "";
    Arg a = {.type = w.found.type[0]};
    if (run(c, &w.found, &a) && a.v.s) snprintf(name, sizeof name, "%s", a.v.s);
    return name;
}

static void line(SeCpu *c, char *s) {
    s = trim(s);
    if (!*s || *s == '#') return;
    if (!strncmp(s, "find ", 5)) { fprintf(stderr, "[story] %u with \"%s\"\n", all(tell, trim(s + 5)), trim(s + 5)); return; }
    char was[300]; snprintf(was, sizeof was, "%s", s);
    Wanted w = {0};
    if (*s == '?') w.kind = QUESTION, s = trim(s + 1);
    char *open = strchr(s, '('), *end = strrchr(s, ')'), *part[ARGS];
    if (!open || !end || end < open) { fprintf(stderr, "[story] not understood: %s\n", was); return; }
    *open = *end = 0;
    if (*trim(open + 1)) {
        int quoted = 0;
        part[w.count++] = open + 1;
        for (char *p = open + 1; *p; p++)
            if (*p == '"') quoted = !quoted;
            else if (*p == ',' && !quoted && w.count < ARGS) *p = 0, part[w.count++] = p + 1;
    }
    w.name = trim(s);
    if (!all(is_it, &w)) { fprintf(stderr, "[story] there is no %s with %u arguments\n", w.name, w.count); return; }
    Arg a[ARGS] = {0};
    for (uint32_t i = 0; i < w.count; i++) {
        char *v = trim(part[i]); size_t n = strlen(v);
        a[i].type = w.found.type[i], a[i].next = i + 1 < w.count ? &a[i + 1] : NULL;
        if (!n) continue;
        if (n >= 2 && *v == '"' && v[n - 1] == '"') v[n - 1] = 0, v++;
        const char *text = strcmp(v, "$host") ? v : host(c);
        switch (base_type(a[i].type)) {
        case 1: a[i].v.i = atoi(text); break;
        case 2: a[i].v.l = atoll(text); break;
        case 3: a[i].v.f = strtof(text, NULL); break;
        default: a[i].v.s = text;
        }
    }
    const uint64_t r = run(c, &w.found, a);
    char out[400]; int n = 0; out[0] = 0;
    if (w.found.kind == QUESTION) for (uint32_t i = 0; i < w.count && n < 380; i++) {
        const int t = base_type(a[i].type);
        n += t == 1 ? snprintf(out + n, sizeof out - n, " %d", a[i].v.i) : t == 2 ? snprintf(out + n, sizeof out - n, " %lld", (long long)a[i].v.l) : t == 3 ? snprintf(out + n, sizeof out - n, " %.2f", a[i].v.f)
                  : snprintf(out + n, sizeof out - n, " %.120s", a[i].v.s ? a[i].v.s : "-");
    }
    fprintf(stderr, "[story] %s: %s%s\n", was, r ? "done" : "REFUSED", out);
}
static int g_waits; // for a press of the left stick
int bg3_story_pressed(void) { return __atomic_exchange_n(&g_waits, 0, __ATOMIC_ACQ_REL); }
static void look(SeCpu *c) {
    enum { RUNNING = 18 };
    static uint64_t last, later;
    static char text[8192];
    static char *rest; // after a "wait"
    static int inside;
    const uint64_t now = os_monotonic_ns();
    if (inside || now - last < 500000000ull) return;
    last = now;
    if (bg3_load_state() != RUNNING || (rest && (now < later || __atomic_load_n(&g_waits, __ATOMIC_ACQUIRE)))) return;
    char *p = rest;
    rest = NULL;
    if (!p) {
        FILE *f = fopen(g_file, "r");
        if (!f) return;
        const size_t n = fread(text, 1, sizeof text - 1, f);
        fclose(f);
        if (remove(g_file)) return; // otherwise it would be done again and again
        text[n] = 0, p = text;
    }
    inside = 1; // a call may bring the next event at once
    for (char *next; p; p = next) {
        next = strchr(p, '\n');
        if (next) *next++ = 0;
        if (!strcmp(p, "press") && next) { rest = next, __atomic_store_n(&g_waits, 1, __ATOMIC_RELEASE); fprintf(stderr, "[story] waits for a press\n"); break; }
        if (!strncmp(p, "wait ", 5)) { rest = next, later = now + strtoull(p + 5, NULL, 10) * 1000000000ull; break; }
        line(c, p);
    }
    inside = 0;
}

static int32_t event(SeCpu *c) {
    const uint64_t self = SYSV_ARG0(c), id = SYSV_ARG1(c), args = SYSV_ARG2(c);
    const uint64_t r = bg3_call_guest(c, g_osiris + EVENT_AT, self, id, args, 0, 0, 0);
    look(c); // after the event, so that the story has seen what happened
    return sysv_ret(c, r);
}
uint64_t bg3_story_import(const char *name) {
    if (strcmp(name, EVENT)) return 0;
    g_file = getenv("BG3_STORY");
    const uint64_t at = bg3_elf_find_export(EVENT);
    if (!g_file || !*g_file || !at) return 0;
    g_osiris = at - EVENT_AT;
    // The version this was written for? (The x86 code itself isn't in memory.)
    if (bg3_elf_find_export("_ZN7COsiris20RegisterDIVFunctionsEP19TOsirisInitFunction") - g_osiris != 0x7e830 || bg3_elf_find_export("_ZN7COsiris11s_AllocatorE") - g_osiris != 0x111698) {
        fprintf(stderr, "[story] another version of libOsiris: off\n");
        return 0;
    }
    fprintf(stderr, "[story] takes lines from %s\n", g_file);
    return bg3_register_trampoline(EVENT, event);
}
