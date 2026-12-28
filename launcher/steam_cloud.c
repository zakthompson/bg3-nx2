// See steam_cloud.h.
#include "steam_cloud.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void cloud_list_free(CloudList *l) { free(l->files); *l = (CloudList){0}; }

// Names become paths on the card: only relative ones, that stay inside their folder
static bool name_ok(const char *t) {
    if (!*t || *t == '/' || strpbrk(t, "\\:*?\"<>|")) return false;
    for (const char *p = t;; p++) {
        const size_t n = strcspn(p, "/");
        if (!n || (n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.')) return false;
        for (size_t i = 0; i < n; i++) if ((unsigned char)p[i] < 32) return false;
        if (!*(p += n)) return true;
    }
}
bool cloud_list_read(const Bytes *a, CloudList *out) {
    *out = (CloudList){0};
    PbField f;
    PbField before[16] = {0}; // the beginnings of names, which the files refer to by number
    size_t n = 0, starts = 0;
    PbIn in = pb_in(a->p, a->len);
    while (pb_next(&in, &f)) {
        if (f.field == 1 && f.type == 0) out->change = f.v;
        else if (f.field == 2 && f.type == 2) n++;
        else if (f.field == 4 && f.type == 2 && starts < 16) before[starts++] = f;
    }
    if (in.bad || n > 100000 || (n && !(out->files = calloc(n, sizeof *out->files)))) goto broken;
    in = pb_in(a->p, a->len);
    while (pb_next(&in, &f)) {
        if (f.field != 2 || f.type != 2) continue;
        CloudFile *c = &out->files[out->n];
        char name[sizeof c->name] = "", start[sizeof c->name] = "";
        uint64_t prefix = UINT64_MAX;
        PbIn one = pb_in(f.p, f.n);
        for (PbField g; pb_next(&one, &g);) {
            if (g.field == 1) { if (!pb_text(&g, name, sizeof name)) goto broken; }
            else if (g.field == 2 && g.type == 2 && g.n == 20) memcpy(c->sha, g.p, 20);
            else if (g.field == 3 && g.type == 0) c->time = g.v;
            else if (g.field == 4 && g.type == 0) c->size = (uint32_t)g.v;
            else if (g.field == 5 && g.type == 0) c->deleted = g.v != 0;
            else if (g.field == 7 && g.type == 0) prefix = g.v;
        }
        if (one.bad) goto broken;
        // no number is number 0 in this protocol, which leaves out what is 0; without any beginnings there is nothing to refer to
        if (starts) {
            if (prefix == UINT64_MAX) prefix = 0;
            if (prefix >= starts || !pb_text(&before[prefix], start, sizeof start)) goto broken;
        }
        if (snprintf(c->name, sizeof c->name, "%s%s", start, name) >= (int)sizeof c->name || !name_ok(c->name)) goto broken;
        out->n++;
    }
    return true;
broken:
    cloud_list_free(out);
    return false;
}
bool cloud_list(SteamLine *s, uint32_t app, CloudList *out) {
    Bytes ask = {0}, answer = {0};
    pb_u64(&ask, 1, app), pb_u64(&ask, 2, 0); // everything since change 0
    const bool ok = steam_call(s, "Cloud.GetAppFileChangelist#1", &ask, &answer, 30) == 1 && cloud_list_read(&answer, out);
    bytes_free(&ask), bytes_free(&answer);
    return ok;
}
