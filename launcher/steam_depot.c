// See steam_depot.h.
#include "steam_depot.h"
#include "steam_cloud.h"
#include "unpack.h"
#include <arm_neon.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

// The console and every Mac of ours have instructions for AES
#ifdef __clang__
#define AES __attribute__((target("aes")))
#else
#define AES __attribute__((target("+aes")))
#endif
static AES uint32_t sub_word(uint32_t w) { // the S-box, with the instruction for encrypting: all four columns alike undo its shift of rows
    return vgetq_lane_u32(vreinterpretq_u32_u8(vaeseq_u8(vreinterpretq_u8_u32(vdupq_n_u32(w)), vdupq_n_u8(0))), 0);
}
static AES void round_keys(const uint8_t key[32], uint8x16_t k[15]) { // for decrypting: the last first
    uint32_t w[60], r = 1;
    memcpy(w, key, 32);
    for (int i = 8; i < 60; i++) {
        uint32_t t = w[i - 1];
        if (i % 8 == 0) t = sub_word(t >> 8 | t << 24) ^ r, r <<= 1;
        else if (i % 8 == 4) t = sub_word(t);
        w[i] = w[i - 8] ^ t;
    }
    for (int i = 0; i < 15; i++) {
        k[i] = vreinterpretq_u8_u32(vld1q_u32(w + 4 * (14 - i)));
        if (i && i < 14) k[i] = vaesimcq_u8(k[i]);
    }
    memset(w, 0, sizeof w);
}
static AES inline uint8x16_t decrypt_block(uint8x16_t b, const uint8x16_t k[15]) {
    for (int i = 0; i < 13; i++) b = vaesimcq_u8(vaesdq_u8(b, k[i]));
    return veorq_u8(vaesdq_u8(b, k[13]), k[14]);
}
AES uint8_t *depot_decrypt(uint8_t *p, size_t n, const uint8_t key[32], size_t *length) {
    if (n < 32 || n % 16) return NULL;
    uint8x16_t k[15];
    round_keys(key, k);
    uint8x16_t before = decrypt_block(vld1q_u8(p), k);
    for (size_t at = 16; at < n; at += 16) {
        const uint8x16_t b = vld1q_u8(p + at);
        vst1q_u8(p + at, veorq_u8(decrypt_block(b, k), before));
        before = b;
    }
    const uint8_t fill = p[n - 1]; // the last block is filled up with its number of extra bytes
    if (!fill || fill > 16) return NULL;
    for (size_t i = n - fill; i < n; i++) if (p[i] != fill) return NULL;
    *length = n - 16 - fill;
    return p + 16;
}

bool depot_key(SteamLine *s, uint32_t app, uint32_t depot, uint8_t key[32]) {
    enum { ASK = 5438, ANSWER = 5439 };
    Bytes ask = {0}, answer = {0};
    uint64_t result = 2, of = 0;
    bool have = false;
    pb_u64(&ask, 1, depot), pb_u64(&ask, 2, app);
    if (steam_ask(s, ASK, ANSWER, &ask, &answer, 20) == 1) {
        PbIn in = pb_in(answer.p, answer.len);
        for (PbField f; pb_next(&in, &f);)
            if (f.field == 1 && f.type == 0) result = f.v;
            else if (f.field == 2 && f.type == 0) of = f.v;
            else if (f.field == 3 && f.type == 2 && f.n == 32) memcpy(key, f.p, 32), have = true;
    }
    bytes_free(&ask), bytes_free(&answer);
    return result == 1 && of == depot && have;
}
int depot_servers(SteamLine *s, char hosts[][128], int most) {
    Bytes ask = {0}, answer = {0};
    int n = 0;
    pb_u64(&ask, 1, 0), pb_u64(&ask, 2, 20);
    if (steam_call(s, "ContentServerDirectory.GetServersForSteamPipe#1", &ask, &answer, 20) == 1) {
        PbIn in = pb_in(answer.p, answer.len);
        for (PbField f; n < most && pb_next(&in, &f);) {
            if (f.field != 1 || f.type != 2) continue;
            char type[40] = "", name[128] = "", tls[40] = "";
            bool other = false; // only for China, for certain games, or a cache in somebody's own network
            PbIn one = pb_in(f.p, f.n);
            for (PbField g; pb_next(&one, &g);)
                if (g.field == 1) pb_text(&g, type, sizeof type);
                else if (g.field == 9) pb_text(&g, name, sizeof name);
                else if (g.field == 12) pb_text(&g, tls, sizeof tls);
                else if ((g.field == 7 || g.field == 10) && g.type == 0) other |= g.v != 0;
                else if (g.field == 13) other = true;
            if (!other && *name && (!strcmp(type, "SteamCache") || !strcmp(type, "CDN")) && (!strcmp(tls, "mandatory") || !strcmp(tls, "optional"))) snprintf(hosts[n++], 128, "%s", name);
        }
    }
    bytes_free(&ask), bytes_free(&answer);
    return n;
}

// "+/" or "-_"; spaces and line ends don't count. The length, or 0
static size_t base64(const uint8_t *p, size_t n, uint8_t *out) {
    uint32_t v = 0;
    size_t bits = 0, o = 0;
    for (size_t i = 0; i < n && p[i] != '='; i++) {
        const uint8_t c = p[i];
        const int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : c <= ' ' ? -1 : -2;
        if (d == -2) return 0;
        if (d < 0) continue;
        v = v << 6 | (uint32_t)d, bits += 6;
        if (bits >= 8) bits -= 8, out[o++] = (uint8_t)(v >> bits);
    }
    return o;
}
static bool name_of(const PbField *f, bool encrypted, const uint8_t key[32], char name[200]) {
    uint8_t t[600];
    if (f->type != 2 || f->n > 700) return false;
    if (!encrypted) { if (!pb_text(f, name, 200)) return false; }
    else {
        size_t n = base64(f->p, f->n, t);
        const uint8_t *plain = n ? depot_decrypt(t, n, key, &n) : NULL;
        while (plain && n && !plain[n - 1]) n--;
        if (!plain || !n || n >= 200 || memchr(plain, 0, n)) return false;
        memcpy(name, plain, n), name[n] = 0;
    }
    for (char *c = name; *c; c++) if (*c == '\\') *c = '/';
    return cloud_name_ok(name); // becomes a path on the card
}
void depot_list_free(DepotList *l) { free(l->files), free(l->pieces); *l = (DepotList){0}; }
// The parts of a list: each a number that says what it is, its length, and a protobuf message
static bool part(const Bytes *b, uint32_t which, PbField *out) {
    for (size_t at = 0; at + 8 <= b->len;) {
        const uint8_t *p = b->p + at;
        const uint32_t is = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24, n = (uint32_t)p[4] | (uint32_t)p[5] << 8 | (uint32_t)p[6] << 16 | (uint32_t)p[7] << 24;
        if (is == 0x32c415ab || n > b->len - at - 8) return false;
        if (is == which) return *out = (PbField){.type = 2, .p = p + 8, .n = n}, true;
        at += 8 + (size_t)n;
    }
    return false;
}
static bool read_piece(const PbField *f, DepotPiece *p) {
    bool sum = false;
    PbIn in = pb_in(f->p, f->n);
    for (PbField g; pb_next(&in, &g);)
        if (g.field == 1 && g.type == 2 && g.n == 20) memcpy(p->sha, g.p, 20), sum = true;
        else if (g.field == 2 && g.type == 5) p->check = (uint32_t)g.v;
        else if (g.field == 3 && g.type == 0) p->at = g.v;
        else if (g.field == 4 && g.type == 0) p->size = (uint32_t)g.v;
        else if (g.field == 5 && g.type == 0) p->packed = (uint32_t)g.v;
    return !in.bad && sum && p->size && p->size <= DEPOT_PIECE_MOST && p->packed && p->packed <= DEPOT_PIECE_MOST + 65536;
}
static int by_place(const void *a, const void *b) { const uint64_t x = ((const DepotPiece *)a)->at, y = ((const DepotPiece *)b)->at; return (x > y) - (x < y); }
bool depot_list_read(const Bytes *came, uint32_t depot, uint64_t manifest, const uint8_t key[32], DepotList *out) {
    *out = (DepotList){.depot = depot, .manifest = manifest};
    Bytes b = {0};
    PbField all, about, f, g;
    uint64_t is_depot = 0, is_manifest = 0, encrypted = 0;
    size_t files = 0, pieces = 0;
    if (came->failed || !unzip_first(came->p, came->len, 64 << 20, &b) || !part(&b, 0x71f617d0, &all) || !part(&b, 0x1f4812be, &about)) goto broken;
    PbIn in = pb_in(about.p, about.n);
    while (pb_next(&in, &f))
        if (f.field == 1 && f.type == 0) is_depot = f.v;
        else if (f.field == 2 && f.type == 0) is_manifest = f.v;
        else if (f.field == 4 && f.type == 0) encrypted = f.v;
    if (is_depot != depot || is_manifest != manifest) goto broken;
    for (in = pb_in(all.p, all.n); pb_next(&in, &f);) {
        if (f.field != 1 || f.type != 2) continue;
        files++;
        PbIn one = pb_in(f.p, f.n);
        while (pb_next(&one, &g)) pieces += g.field == 6 && g.type == 2;
    }
    if (in.bad || !files || files > 100000 || pieces > 2000000) goto broken;
    if (!(out->files = calloc(files, sizeof *out->files)) || !(out->pieces = calloc(pieces + 1, sizeof *out->pieces))) goto broken;
    for (in = pb_in(all.p, all.n); pb_next(&in, &f);) {
        if (f.field != 1 || f.type != 2) continue;
        DepotFile *d = &out->files[out->n];
        bool named = false;
        uint64_t covered = 0;
        d->pieces = out->pieces + out->piece_count;
        PbIn one = pb_in(f.p, f.n);
        while (pb_next(&one, &g)) {
            if (g.field == 1) { if (!(named = name_of(&g, encrypted, key, d->name))) goto broken; }
            else if (g.field == 2 && g.type == 0) d->size = g.v;
            else if (g.field == 3 && g.type == 0) d->folder = g.v & 64;
            else if (g.field == 5 && g.type == 2 && g.n == 20) memcpy(d->sha, g.p, 20);
            else if (g.field == 6 && g.type == 2 && !read_piece(&g, &d->pieces[d->n++])) goto broken;
            else if (g.field == 7 && g.n) goto broken; // a link to another file: there are none in this game
        }
        if (one.bad || !named) goto broken;
        // The pieces have to make up the file, without a gap and without one over another
        qsort(d->pieces, d->n, sizeof *d->pieces, by_place);
        for (size_t i = 0; i < d->n; covered += d->pieces[i++].size) if (d->pieces[i].at != covered) goto broken;
        if (covered != d->size) goto broken;
        out->n++, out->piece_count += d->n;
    }
    return bytes_free(&b), true;
broken:
    bytes_free(&b), depot_list_free(out);
    return false;
}
bool depot_list(SteamLine *s, uint32_t app, uint32_t depot, uint64_t manifest, const uint8_t key[32], const char *host, DepotList *out) {
    Bytes ask = {0}, answer = {0}, came = {0};
    uint64_t code = 0;
    char path[160];
    pb_u64(&ask, 1, app), pb_u64(&ask, 2, depot), pb_u64(&ask, 3, manifest), pb_str(&ask, 4, "public");
    if (steam_call(s, "ContentServerDirectory.GetManifestRequestCode#1", &ask, &answer, 20) == 1) {
        PbIn in = pb_in(answer.p, answer.len);
        for (PbField f; pb_next(&in, &f);) if (f.field == 1 && f.type == 0) code = f.v;
    }
    snprintf(path, sizeof path, "/depot/%u/manifest/%llu/5/%llu", depot, (unsigned long long)manifest, (unsigned long long)code);
    const bool ok = code && steam_fetch(s, host, path, NULL, 0, 64 << 20, &came) && depot_list_read(&came, depot, manifest, key, out);
    bytes_free(&ask), bytes_free(&answer), bytes_free(&came);
    return ok;
}

void depot_piece_path(uint32_t depot, const DepotPiece *p, char path[80]) {
    int n = snprintf(path, 80, "/depot/%u/chunk/", depot);
    for (int i = 0; i < 20; i++) n += snprintf(path + n, (size_t)(80 - n), "%02x", p->sha[i]);
}
bool depot_piece_open(Bytes *came, const uint8_t key[32], const DepotPiece *p, uint8_t *out) {
    size_t n;
    uint8_t sum[20];
    const uint8_t *b = came->failed ? NULL : depot_decrypt(came->p, came->len, key, &n);
    if (!b || !unpack_piece(b, n, out, p->size)) return false;
    sha1(out, p->size, sum);
    return !memcmp(sum, p->sha, 20);
}
