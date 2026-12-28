// See steam_cloud.h.
#include "steam_cloud.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

void cloud_list_free(CloudList *l) { free(l->files); *l = (CloudList){0}; }

// Names become paths on the card: only relative ones, that stay inside their folder
bool cloud_name_ok(const char *t) {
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
    PbField *before = NULL; // the beginnings of names, which the files refer to by number: one for each save's folder
    size_t n = 0, starts = 0, at = 0;
    PbIn in = pb_in(a->p, a->len);
    while (pb_next(&in, &f)) {
        if (f.field == 1 && f.type == 0) out->change = f.v;
        else if (f.field == 2 && f.type == 2) n++;
        else if (f.field == 4 && f.type == 2) starts++;
    }
    if (in.bad || n > 100000 || starts > 100000 || (n && !(out->files = calloc(n, sizeof *out->files)))) goto broken;
    if (starts && !(before = calloc(starts, sizeof *before))) goto broken;
    in = pb_in(a->p, a->len);
    while (pb_next(&in, &f)) if (f.field == 4 && f.type == 2) before[at++] = f;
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
        if (snprintf(c->name, sizeof c->name, "%s%s", start, name) >= (int)sizeof c->name || !cloud_name_ok(c->name)) goto broken;
        out->n++;
    }
    free(before);
    return true;
broken:
    free(before);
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

bool cloud_room(SteamLine *s, uint32_t app, uint64_t *files, uint64_t *bytes) {
    Bytes ask = {0}, answer = {0};
    uint64_t v[5] = {0}; // 1: files there, 2: bytes there, 3: files at most, 4: bytes at most
    pb_u64(&ask, 1, app);
    bool ok = steam_call(s, "Cloud.ClientGetAppQuotaUsage#1", &ask, &answer, 15) == 1;
    PbIn in = pb_in(answer.p, answer.len);
    for (PbField f; ok && pb_next(&in, &f);) if (f.field < 5 && f.type == 0) v[f.field] = f.v;
    ok = ok && !in.bad && v[3] && v[4];
    if (ok) *files = v[3] > v[1] ? v[3] - v[1] : 0, *bytes = v[4] > v[2] ? v[4] - v[2] : 0;
    bytes_free(&ask), bytes_free(&answer);
    return ok;
}

static uint32_t turn(uint32_t v, int n) { return v << n | v >> (32 - n); }
void sha1(const void *data, size_t n, uint8_t out[20]) { // FIPS 180-4; here a checksum, as Steam uses it, not a protection
    uint32_t h[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    const uint8_t *p = data;
    const size_t rest = n % 64, whole = n - rest;
    uint8_t end[128] = {0};
    if (rest) memcpy(end, p + whole, rest);
    end[rest] = 0x80;
    const size_t tail = rest < 56 ? 64 : 128;
    for (int i = 0; i < 8; i++) end[tail - 1 - i] = (uint8_t)((uint64_t)n * 8 >> (8 * i));
    for (size_t at = 0; at < whole + tail; at += 64) {
        const uint8_t *b = at < whole ? p + at : end + (at - whole);
        uint32_t w[80], a = h[0], c1 = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 16; i++) w[i] = (uint32_t)b[4 * i] << 24 | (uint32_t)b[4 * i + 1] << 16 | (uint32_t)b[4 * i + 2] << 8 | b[4 * i + 3];
        for (int i = 16; i < 80; i++) w[i] = turn(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        for (int i = 0; i < 80; i++) {
            const uint32_t f = i < 20 ? (c1 & c) | (~c1 & d) : i < 40 || i >= 60 ? c1 ^ c ^ d : (c1 & c) | (c1 & d) | (c & d);
            static const uint32_t k[4] = {0x5a827999, 0x6ed9eba1, 0x8f1bbcdc, 0xca62c1d6};
            const uint32_t t = turn(a, 5) + f + e + k[i / 20] + w[i];
            e = d, d = c, c = turn(c1, 30), c1 = a, a = t;
        }
        h[0] += a, h[1] += c1, h[2] += c, h[3] += d, h[4] += e;
    }
    for (int i = 0; i < 20; i++) out[i] = (uint8_t)(h[i / 4] >> (24 - 8 * (i % 4)));
}

static bool as_listed(const void *p, size_t n, const CloudFile *f) {
    uint8_t sum[20];
    if (n != f->size) return false;
    sha1(p, n, sum);
    return !memcmp(sum, f->sha, 20);
}
bool cloud_open(const Bytes *came, const CloudFile *f, Bytes *out) {
    out->len = 0;
    if (came->failed) return false;
    if (as_listed(came->p, came->len, f)) return bytes_add(out, came->p, came->len), !out->failed;
    // A zip with one file in it. Its own sizes may be missing at the front, but the list says how large it has to become
    const uint8_t *p = came->p;
    if (came->len < 30 || memcmp(p, "PK\3\4", 4) || (p[6] & 1)) return false;
    const int how = p[8] | p[9] << 8;
    const size_t at = 30 + (size_t)(p[26] | p[27] << 8) + (size_t)(p[28] | p[29] << 8);
    if (at > came->len) return false;
    uint8_t *open = malloc(f->size ? f->size : 1);
    bool ok = open != NULL;
    if (ok && how == 0) {
        ok = came->len - at >= f->size;
        if (ok && f->size) memcpy(open, p + at, f->size);
    } else if (ok && how == 8) {
        z_stream z = {.next_in = (Bytef *)(uintptr_t)(p + at), .avail_in = (uInt)(came->len - at)};
        ok = inflateInit2(&z, -15) == Z_OK;
        if (ok) {
            z.next_out = open, z.avail_out = f->size;
            ok = inflate(&z, Z_FINISH) == Z_STREAM_END && !z.avail_out;
            inflateEnd(&z);
        }
    } else ok = false;
    ok = ok && as_listed(open, f->size, f);
    if (ok) bytes_add(out, open, f->size), ok = !out->failed;
    free(open);
    return ok;
}
enum { LINES = 16 };
// A line of a request, as Steam wants it sent along to the file server
static bool header(const PbField *f, char line[512]) {
    char name[100] = "", value[400] = "";
    PbIn in = pb_in(f->p, f->n);
    bool ok = f->type == 2;
    for (PbField h; ok && pb_next(&in, &h);) ok = h.field == 1 ? pb_text(&h, name, sizeof name) : h.field == 2 ? pb_text(&h, value, sizeof value) : true;
    ok = ok && !in.bad && *name && !strpbrk(name, ":\r\n") && !strpbrk(value, "\r\n");
    if (ok) snprintf(line, 512, "%s: %s", name, value);
    return ok;
}
bool cloud_get(SteamLine *s, uint32_t app, const CloudFile *f, Bytes *out) {
    Bytes ask = {0}, answer = {0}, came = {0};
    char host[256] = "", path[1500] = "", (*lines)[512] = calloc(LINES, sizeof *lines);
    int count = 0;
    pb_u64(&ask, 1, app), pb_str(&ask, 2, f->name), pb_u64(&ask, 3, 1);
    bool ok = lines && f->size <= 256u << 20 && steam_call(s, "Cloud.ClientFileDownload#1", &ask, &answer, 30) == 1;
    PbIn in = pb_in(answer.p, answer.len);
    for (PbField g; ok && pb_next(&in, &g);) {
        if (g.field == 7) ok = pb_text(&g, host, sizeof host);
        else if (g.field == 8) ok = pb_text(&g, path, sizeof path);
        else if (g.field == 11 && g.type == 0 && g.v) ok = false; // encrypted: we never ask for that
        else if (g.field == 10 && g.type == 2) {
            ok = count < LINES && header(&g, lines[count++]);
        }
    }
    // packed it can be slightly larger than it was
    ok = ok && !in.bad && steam_fetch(s, host, path, lines, count, (size_t)f->size + f->size / 8 + 4096, &came) && cloud_open(&came, f, out);
    free(lines);
    bytes_free(&ask), bytes_free(&answer), bytes_free(&came);
    return ok;
}

// One piece of a file, to where Steam wants it
static bool put_block(SteamLine *s, const PbField *f, const Bytes *b, size_t *covered) {
    char host[256] = "", path[1500] = "", (*lines)[512] = calloc(LINES, sizeof *lines);
    uint64_t method = 0, at = 0, n = 0;
    int count = 0;
    PbField body = {0};
    PbIn in = pb_in(f->p, f->n);
    bool ok = lines && f->type == 2;
    for (PbField g; ok && pb_next(&in, &g);) {
        if (g.field == 1) ok = pb_text(&g, host, sizeof host);
        else if (g.field == 2) ok = pb_text(&g, path, sizeof path);
        else if (g.field == 4 && g.type == 0) method = g.v;
        else if (g.field == 5) ok = count < LINES && header(&g, lines[count++]);
        else if (g.field == 6 && g.type == 0) at = g.v;
        else if (g.field == 7 && g.type == 0) n = g.v;
        else if (g.field == 8 && g.type == 2) body = g;
    }
    ok = ok && !in.bad && (method == 3 || method == 4) && at <= b->len && n <= b->len - at;
    if (ok) ok = steam_send(s, host, path, lines, count, method == 3 ? "POST" : "PUT", body.n ? body.p : b->p + at, body.n ? body.n : (size_t)n);
    if (ok && !body.n) *covered += (size_t)n;
    free(lines);
    return ok;
}
bool cloud_put(SteamLine *s, uint32_t app, uint64_t client, const char *name, uint64_t time, const Bytes *b) {
    if (!cloud_name_ok(name) || b->failed || !b->len || b->len > 256u << 20) return false;
    Bytes ask = {0}, answer = {0};
    uint8_t sum[20];
    uint64_t batch = 0;
    sha1(b->p, b->len, sum);
    pb_u64(&ask, 1, app), pb_str(&ask, 2, "Switch 2"), pb_str(&ask, 3, name);
    if (client) pb_u64(&ask, 5, client);
    if (steam_call(s, "Cloud.BeginAppUploadBatch#1", &ask, &answer, 30) == 1) {
        PbIn in = pb_in(answer.p, answer.len);
        for (PbField f; pb_next(&in, &f);) if (f.field == 1 && f.type == 0) batch = f.v;
        if (in.bad) batch = 0;
    }
    bytes_free(&ask), bytes_free(&answer);
    if (!batch) return false;
    pb_u64(&ask, 1, app), pb_u64(&ask, 2, b->len), pb_u64(&ask, 3, b->len), pb_bytes(&ask, 4, sum, 20), pb_u64(&ask, 5, time), pb_str(&ask, 6, name);
    pb_u64(&ask, 7, UINT32_MAX), pb_u64(&ask, 10, 0), pb_u64(&ask, 11, 0), pb_u64(&ask, 13, batch); // for all systems, as Steam lists this game's saves; not encrypted
    const bool begun = steam_call(s, "Cloud.ClientBeginFileUpload#1", &ask, &answer, 30) == 1;
    bool ok = begun;
    size_t covered = 0, blocks = 0;
    PbIn in = pb_in(answer.p, answer.len);
    for (PbField f; ok && pb_next(&in, &f);) {
        if (f.field == 1 && f.type == 0 && f.v) ok = false;
        else if (f.field == 2) blocks++, ok = put_block(s, &f, b, &covered);
    }
    ok = ok && !in.bad && (!blocks || covered == b->len); // no blocks: Steam has these contents already
    bytes_free(&ask), bytes_free(&answer);
    steam_finish(s, true); // stopped or not, Steam is told how it ended
    if (begun) {
        bool taken = false;
        pb_u64(&ask, 1, ok), pb_u64(&ask, 2, app), pb_bytes(&ask, 3, sum, 20), pb_str(&ask, 4, name);
        if (steam_call(s, "Cloud.ClientCommitFileUpload#1", &ask, &answer, ok ? 30 : 5) == 1) {
            in = pb_in(answer.p, answer.len);
            for (PbField f; pb_next(&in, &f);) if (f.field == 1 && f.type == 0) taken = f.v != 0;
        }
        ok = ok && taken && !in.bad;
        bytes_free(&ask), bytes_free(&answer);
    }
    pb_u64(&ask, 1, app), pb_u64(&ask, 2, batch), pb_u64(&ask, 3, ok ? 1 : 2);
    ok = steam_call(s, "Cloud.CompleteAppUploadBatchBlocking#1", &ask, &answer, ok ? 30 : 5) == 1 && ok;
    steam_finish(s, false);
    bytes_free(&ask), bytes_free(&answer);
    return ok;
}
bool cloud_delete(SteamLine *s, uint32_t app, uint64_t client, const char *name) {
    if (!cloud_name_ok(name)) return false;
    Bytes ask = {0}, answer = {0};
    uint64_t batch = 0;
    pb_u64(&ask, 1, app), pb_str(&ask, 2, "Switch 2"), pb_str(&ask, 4, name);
    if (client) pb_u64(&ask, 5, client);
    if (steam_call(s, "Cloud.BeginAppUploadBatch#1", &ask, &answer, 30) == 1) {
        PbIn in = pb_in(answer.p, answer.len);
        for (PbField f; pb_next(&in, &f);) if (f.field == 1 && f.type == 0) batch = f.v;
        if (in.bad) batch = 0;
    }
    bytes_free(&ask), bytes_free(&answer);
    if (!batch) return false;
    steam_finish(s, true); // as with sending: Steam is told how it ended
    pb_u64(&ask, 1, app), pb_str(&ask, 2, name), pb_u64(&ask, 3, 1), pb_u64(&ask, 4, batch); // 3: deleted on purpose
    bool ok = steam_call(s, "Cloud.ClientDeleteFile#1", &ask, &answer, 30) == 1;
    bytes_free(&ask), bytes_free(&answer);
    pb_u64(&ask, 1, app), pb_u64(&ask, 2, batch), pb_u64(&ask, 3, ok ? 1 : 2);
    ok = steam_call(s, "Cloud.CompleteAppUploadBatchBlocking#1", &ask, &answer, ok ? 30 : 5) == 1 && ok;
    steam_finish(s, false);
    bytes_free(&ask), bytes_free(&answer);
    return ok;
}
