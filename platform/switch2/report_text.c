#include "report_text.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef struct { const uint8_t *at, *end; } In;
typedef struct { char *text; size_t room, n; } Out;
enum { NOTHING, NIL, BOOL, WHOLE, SIGNED, FRACTION, TEXT, BYTES, LIST, MAP };
typedef struct { int kind; uint64_t value; const uint8_t *data; } Item; // value: the number, or how long it is

static void say(Out *o, const char *format, ...) {
    va_list args;
    va_start(args, format);
    const int n = o->n < o->room ? vsnprintf(o->text + o->n, o->room - o->n, format, args) : 0;
    va_end(args);
    if (n > 0) o->n = o->n + (size_t)n < o->room ? o->n + (size_t)n : o->room;
}
static int number(In *in, int bytes, uint64_t *v) { // the most significant byte comes first
    if (in->end - in->at < bytes) return 0;
    for (*v = 0; bytes; bytes--) *v = *v << 8 | *in->at++;
    return 1;
}
static Item next(In *in) { // of a list or map only the head
    const Item none = {NOTHING, 0, NULL};
    if (in->at >= in->end) return none;
    const uint8_t b = *in->at++;
    Item it = {NOTHING, 0, NULL};
    int bytes = 0;
    size_t extra = 0; // the type of an extension
    if (b < 0x80) return (Item){WHOLE, b, NULL};
    if (b >= 0xe0) return (Item){SIGNED, (uint64_t)(int64_t)(int8_t)b, NULL};
    if (b < 0x90) return (Item){MAP, b & 15, NULL};
    if (b < 0xa0) return (Item){LIST, b & 15, NULL};
    if (b < 0xc0) it.kind = TEXT, it.value = b & 31;
    else if (b == 0xc0) return (Item){NIL, 0, NULL};
    else if (b == 0xc2 || b == 0xc3) return (Item){BOOL, b & 1, NULL};
    else if (b >= 0xc4 && b <= 0xc6) it.kind = BYTES, bytes = 1 << (b - 0xc4);
    else if (b >= 0xc7 && b <= 0xc9) it.kind = BYTES, bytes = 1 << (b - 0xc7), extra = 1;
    else if (b == 0xca || b == 0xcb) it.kind = FRACTION, bytes = b == 0xca ? 4 : 8;
    else if (b >= 0xcc && b <= 0xcf) it.kind = WHOLE, bytes = 1 << (b - 0xcc);
    else if (b >= 0xd0 && b <= 0xd3) it.kind = SIGNED, bytes = 1 << (b - 0xd0);
    else if (b >= 0xd4 && b <= 0xd8) it.kind = BYTES, it.value = 1u << (b - 0xd4), extra = 1;
    else if (b >= 0xd9 && b <= 0xdb) it.kind = TEXT, bytes = 1 << (b - 0xd9);
    else if (b >= 0xdc && b <= 0xdf) it.kind = b < 0xde ? LIST : MAP, bytes = b & 1 ? 4 : 2;
    if (it.kind == NOTHING || (bytes && !number(in, bytes, &it.value))) return none;
    if (it.kind == SIGNED && bytes < 8) it.value = (uint64_t)((int64_t)(it.value << (64 - bytes * 8)) >> (64 - bytes * 8));
    if (it.kind == TEXT || it.kind == BYTES) {
        if ((size_t)(in->end - in->at) < extra || it.value > (uint64_t)(in->end - in->at) - extra) return none;
        it.data = in->at += extra;
        in->at += it.value;
    }
    return it;
}
// Writes it if `o` isn't null; either way the reader is past it afterwards. 0: the body has ended.
static int value(In *in, Out *o, int depth) {
    const Item it = next(in);
    Out nowhere = {NULL, 0, 0};
    if (!o) o = &nowhere;
    switch (it.kind) {
    case NOTHING: return 0;
    case NIL: say(o, "nil"); break;
    case BOOL: say(o, it.value ? "yes" : "no"); break;
    case WHOLE: say(o, it.value > 0xffff ? "0x%llx" : "%llu", (unsigned long long)it.value); break;
    case SIGNED: say(o, "%lld", (long long)it.value); break;
    case FRACTION: say(o, "a fraction"); break;
    case TEXT:
        for (uint64_t i = 0; i < it.value && i < 200; i++) say(o, "%c", it.data[i] >= ' ' && it.data[i] < 127 ? it.data[i] : '?');
        break;
    case BYTES:
        for (uint64_t i = 0; i < it.value && i < 64; i++) say(o, "%02x", it.data[i]);
        if (it.value > 64) say(o, "... %llu bytes", (unsigned long long)it.value);
        break;
    default:
        if (depth == 4) return 0;
        say(o, "[");
        for (uint64_t i = 0, n = it.kind == MAP ? it.value * 2 : it.value; i < n; i++) {
            if (i) say(o, " ");
            if (!value(in, o, depth + 1)) return 0;
        }
        say(o, "]");
    }
    return 1;
}
static int about_the_crash(const char *name) {
    static const char *const part[] = {"Error", "Program", "Abort", "Crash", "Exception", "Register", "Result", "Fault", "Stack", "Backtrace",
                                       "ElapsedTime", "OccurrenceT", "OccurrenceTick", "Memory", "ThreadName", "Fatal", "Resource"};
    if (strstr(name, "Address") && !strstr(name, "Module") && !strstr(name, "Fault") && !strstr(name, "Start")) return 0; // of networks
    for (size_t i = 0; i < sizeof part / sizeof *part; i++) if (strstr(name, part[i])) return 1;
    return 0;
}
int report_text(const uint8_t *body, size_t size, int names, char *out, size_t room) {
    In in = {body, body + size};
    Out o = {out, room, 0};
    if (room) *out = 0;
    const Item head = next(&in);
    if (head.kind != MAP) return -1;
    int fields = 0;
    for (uint64_t i = 0; i < head.value; i++) {
        const Item key = next(&in);
        if (key.kind != TEXT) break;
        char name[80];
        snprintf(name, sizeof name, "%.*s", (int)(key.value < sizeof name ? key.value : sizeof name - 1), (const char *)key.data);
        const int tell = about_the_crash(name);
        if (tell || names) say(&o, tell ? "%s=" : "%s", name);
        if (!value(&in, tell ? &o : NULL, 0)) break;
        if (tell || names) say(&o, "; ");
        fields++;
    }
    return fields;
}
