// See steam_wire.h. The numbers of messages and fields are those of JavaSteam's descriptions (MIT).
#include "steam_wire.h"
#include <stdlib.h>
#include <string.h>

static void wipe(void *p, size_t n) { for (volatile uint8_t *v = p; n--; v++) *v = 0; }

void bytes_add(Bytes *b, const void *p, size_t n) {
    if (b->failed || !n) return;
    if (n > SIZE_MAX / 4 || b->len > SIZE_MAX / 4) { b->failed = true; return; }
    if (b->len + n > b->cap) { // no realloc: it would leave the old bytes behind
        size_t cap = (b->len + n) * 2;
        uint8_t *more = malloc(cap);
        if (!more) { b->failed = true; return; }
        if (b->len) memcpy(more, b->p, b->len);
        if (b->p) wipe(b->p, b->len);
        free(b->p);
        b->p = more, b->cap = cap;
    }
    memcpy(b->p + b->len, p, n), b->len += n;
}
void bytes_drop(Bytes *b, size_t n) {
    if (n > b->len) n = b->len;
    if (!n) return;
    memmove(b->p, b->p + n, b->len - n);
    wipe(b->p + b->len - n, n);
    b->len -= n;
}
void bytes_free(Bytes *b) {
    if (b->p) wipe(b->p, b->cap);
    free(b->p);
    *b = (Bytes){0};
}

static void varint(Bytes *b, uint64_t v) {
    uint8_t t[10];
    size_t n = 0;
    do t[n++] = (uint8_t)((v & 127) | (v > 127 ? 128 : 0)); while (v >>= 7);
    bytes_add(b, t, n);
}
static void number(Bytes *b, uint64_t v, int size) { // little-endian
    uint8_t t[8];
    for (int i = 0; i < size; i++) t[i] = (uint8_t)(v >> (8 * i));
    bytes_add(b, t, (size_t)size);
}
static uint64_t number_read(const uint8_t *p, int size) {
    uint64_t v = 0;
    for (int i = 0; i < size; i++) v |= (uint64_t)p[i] << (8 * i);
    return v;
}
void pb_u64(Bytes *b, uint32_t field, uint64_t v) { varint(b, (uint64_t)field << 3), varint(b, v); }
void pb_fixed32(Bytes *b, uint32_t field, uint32_t v) { varint(b, (uint64_t)field << 3 | 5), number(b, v, 4); }
void pb_fixed64(Bytes *b, uint32_t field, uint64_t v) { varint(b, (uint64_t)field << 3 | 1), number(b, v, 8); }
void pb_bytes(Bytes *b, uint32_t field, const void *p, size_t n) { varint(b, (uint64_t)field << 3 | 2), varint(b, n), bytes_add(b, p, n); }
void pb_str(Bytes *b, uint32_t field, const char *s) { pb_bytes(b, field, s, strlen(s)); }

PbIn pb_in(const void *p, size_t n) { return (PbIn){p, n ? (const uint8_t *)p + n : p, false}; }
static bool varint_read(PbIn *in, uint64_t *v) {
    *v = 0;
    for (int shift = 0; shift < 70 && in->p < in->end; shift += 7) {
        uint8_t c = *in->p++;
        if (shift == 63 && c > 1) return false;
        *v |= (uint64_t)(c & 127) << shift;
        if (c < 128) return true;
    }
    return false;
}
bool pb_next(PbIn *in, PbField *f) {
    *f = (PbField){0};
    if (in->bad || in->p == in->end) return false;
    uint64_t key;
    in->bad = true;
    if (!varint_read(in, &key) || key >> 32 || !(key >> 3)) return false;
    f->field = (uint32_t)(key >> 3), f->type = key & 7;
    const size_t left = (size_t)(in->end - in->p);
    if (f->type == 0) {
        if (!varint_read(in, &f->v)) return false;
    } else if (f->type == 1 || f->type == 5) {
        const int size = f->type == 1 ? 8 : 4;
        if (left < (size_t)size) return false;
        f->v = number_read(in->p, size), in->p += size;
    } else if (f->type == 2) {
        uint64_t n;
        if (!varint_read(in, &n) || n > (size_t)(in->end - in->p)) return false;
        f->p = in->p, f->n = (size_t)n, in->p += n;
    } else return false;
    in->bad = false;
    return true;
}
bool pb_text(const PbField *f, char *to, size_t cap) {
    if (!cap) return false;
    to[0] = 0;
    if (f->type != 2 || f->n >= cap || (f->n && memchr(f->p, 0, f->n))) return false;
    if (f->n) memcpy(to, f->p, f->n);
    to[f->n] = 0;
    return true;
}

#define PROTO 0x80000000u // the packet's head is a protobuf message; all are today
void steam_packet(Bytes *to, uint32_t kind, uint64_t steamid, int32_t session, uint64_t job, const char *method, const Bytes *body) {
    Bytes head = {0};
    if (steamid) pb_fixed64(&head, 1, steamid);
    if (session) pb_u64(&head, 2, (uint64_t)(int64_t)session);
    if (job != STEAM_NO_JOB) pb_fixed64(&head, 10, job);
    if (method) pb_str(&head, 12, method), pb_u64(&head, 32, 1); // realm 1: the ordinary Steam
    number(to, kind | PROTO, 4), number(to, head.len, 4);
    bytes_add(to, head.p, head.len);
    if (body) bytes_add(to, body->p, body->len);
    to->failed |= head.failed || (body && body->failed);
    bytes_free(&head);
}
bool steam_packet_read(const void *data, size_t n, SteamPacket *out) {
    const uint8_t *p = data;
    *out = (SteamPacket){.job = STEAM_NO_JOB, .result = 2}; // 2: failure, as long as nothing else is said
    if (n < 8) return false;
    const uint32_t kind = (uint32_t)number_read(p, 4), head = (uint32_t)number_read(p + 4, 4);
    if (!(kind & PROTO) || head > n - 8) return false;
    out->kind = kind & ~PROTO, out->body = p + 8 + head, out->n = n - 8 - head;
    PbIn in = pb_in(p + 8, head);
    for (PbField f; pb_next(&in, &f);) {
        if (f.field == 1 && f.type == 1) out->steamid = f.v;
        else if (f.field == 2 && f.type == 0) out->session = (int32_t)f.v;
        else if (f.field == 11 && f.type == 1) out->job = f.v;
        else if (f.field == 13 && f.type == 0) out->result = (int32_t)f.v;
    }
    return !in.bad;
}

void ws_frame(Bytes *to, int op, uint32_t mask, const void *p, size_t n) {
    uint8_t head[14] = {(uint8_t)(0x80 | op)}, key[4];
    size_t h = 2;
    if (n < 126) head[1] = (uint8_t)(0x80 | n);
    else {
        const int size = n < 65536 ? 2 : 8;
        head[1] = 0x80 | (size == 2 ? 126 : 127);
        for (int i = 0; i < size; i++) head[h++] = (uint8_t)((uint64_t)n >> (8 * (size - 1 - i)));
    }
    for (int i = 0; i < 4; i++) head[h++] = key[i] = (uint8_t)(mask >> (8 * i));
    bytes_add(to, head, h);
    const size_t at = to->len;
    bytes_add(to, p, n);
    if (!to->failed) for (size_t i = 0; i < n; i++) to->p[at + i] ^= key[i & 3];
}
long ws_frame_read(const void *data, size_t n, size_t most, WsFrame *f) {
    const uint8_t *p = data;
    if (n < 2) return 0;
    const int op = p[0] & 15;
    if ((p[0] & 0x70) || (p[1] & 0x80)) return -1; // extensions weren't agreed on, and a server doesn't mask
    if (op > WS_PONG || (op > WS_BINARY && op < WS_CLOSE)) return -1;
    uint64_t size = p[1] & 127;
    size_t head = 2;
    if (op >= WS_CLOSE && (size > 125 || !(p[0] & 0x80))) return -1;
    if (size >= 126) {
        const size_t more = size == 126 ? 2 : 8;
        if (n < head + more) return 0;
        size = 0;
        for (size_t i = 0; i < more; i++) size = size << 8 | p[head + i];
        head += more;
    }
    if (size > most) return -1;
    if (size > n - head) return 0;
    *f = (WsFrame){op, p[0] >> 7, p + head, (size_t)size};
    return (long)(head + (size_t)size);
}
