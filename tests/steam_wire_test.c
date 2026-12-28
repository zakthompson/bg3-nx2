// Steam's messages (launcher/steam_wire.c): known bytes, there and back, and broken input, which must be refused without reading outside it.
#include "../launcher/steam_wire.c"
#include <stdio.h>
#define CHECK(x) do { if (!(x)) { printf("steam_wire_test: line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static uint32_t dice = 1;
static uint32_t roll(void) { dice ^= dice << 13, dice ^= dice >> 17, dice ^= dice << 5; return dice; }

int main(void) {
    { // the examples of protobuf's own documentation: 150 in field 1, "testing" in field 2
        Bytes b = {0};
        pb_u64(&b, 1, 150), pb_str(&b, 2, "testing");
        CHECK(b.len == 12 && !memcmp(b.p, "\x08\x96\x01\x12\x07testing", 12));
        PbIn in = pb_in(b.p, b.len);
        PbField f;
        char t[8];
        CHECK(pb_next(&in, &f) && f.field == 1 && f.type == 0 && f.v == 150);
        CHECK(pb_next(&in, &f) && f.field == 2 && pb_text(&f, t, sizeof t) && !strcmp(t, "testing"));
        CHECK(!pb_text(&f, t, 7) && !t[0]); // one byte too small
        CHECK(!pb_next(&in, &f) && !in.bad);
        for (size_t cut = 1; cut < b.len; cut++) { // every cut end is either a whole field or refused
            in = pb_in(b.p, cut);
            while (pb_next(&in, &f)) {}
            CHECK(in.bad == (cut != 3));
        }
        bytes_free(&b);
        CHECK(!b.p && !b.len);
    }
    { // the largest numbers
        Bytes b = {0};
        pb_u64(&b, 536870911, UINT64_MAX), pb_fixed64(&b, 1, 0x0102030405060708u);
        PbIn in = pb_in(b.p, b.len);
        PbField f;
        CHECK(pb_next(&in, &f) && f.field == 536870911 && f.v == UINT64_MAX);
        CHECK(pb_next(&in, &f) && f.type == 1 && f.v == 0x0102030405060708u);
        bytes_free(&b);
    }
    { // a packet: the answer to it comes with the job as its target
        Bytes body = {0}, b = {0};
        pb_u64(&body, 1, 65581);
        steam_packet(&b, STEAM_HELLO, 0, 0, STEAM_NO_JOB, NULL, &body);
        CHECK(b.len == 12 && !memcmp(b.p, "\x4d\x26\x00\x80\0\0\0\0\x08\xad\x80\x04", 12));
        b.len = 0;
        steam_packet(&b, STEAM_CALL, 76561197960265729u, -7, 5, "Cloud.GetAppFileChangelist#1", &body);
        SteamPacket s;
        CHECK(steam_packet_read(b.p, b.len, &s) && s.kind == STEAM_CALL && s.steamid == 76561197960265729u && s.session == -7);
        CHECK(s.n == body.len && !memcmp(s.body, body.p, s.n) && s.job == STEAM_NO_JOB && s.result == 2);
        for (size_t cut = 0; cut < b.len - body.len; cut++) CHECK(!steam_packet_read(b.p, cut, &s));
        Bytes head = {0}, r = {0};
        pb_fixed64(&head, 11, 5), pb_u64(&head, 13, 1);
        number(&r, STEAM_REPLY | PROTO, 4), number(&r, head.len, 4), bytes_add(&r, head.p, head.len);
        CHECK(steam_packet_read(r.p, r.len, &s) && s.kind == STEAM_REPLY && s.job == 5 && s.result == 1 && s.n == 0);
        bytes_free(&body), bytes_free(&b), bytes_free(&head), bytes_free(&r);
    }
    { // WebSocket: the masked "Hello" of RFC 6455, then all three ways to write a size
        Bytes b = {0};
        ws_frame(&b, WS_TEXT, 0x3d21fa37, "Hello", 5);
        CHECK(b.len == 11 && !memcmp(b.p, "\x81\x85\x37\xfa\x21\x3d\x7f\x9f\x4d\x51\x58", 11));
        bytes_free(&b);
        const size_t sizes[] = {0, 1, 125, 126, 65535, 65536, 70000};
        for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
            const size_t n = sizes[i];
            uint8_t *data = malloc(n + 1);
            for (size_t k = 0; k < n; k++) data[k] = (uint8_t)roll();
            ws_frame(&b, WS_BINARY, 0, data, n); // a mask of 0 changes nothing: take it out and it is a server's frame
            const size_t head = b.len - n - 4;
            Bytes server = {0};
            bytes_add(&server, b.p, head), server.p[1] &= 127, bytes_add(&server, b.p + head + 4, n);
            WsFrame f;
            CHECK(ws_frame_read(server.p, server.len, 70000, &f) == (long)server.len && f.op == WS_BINARY && f.last && f.n == n);
            CHECK(!n || !memcmp(f.p, data, n));
            CHECK(ws_frame_read(server.p, server.len - 1, 70000, &f) == 0);
            CHECK(!n || ws_frame_read(server.p, server.len, n - 1, &f) == -1);
            CHECK(ws_frame_read(b.p, b.len, 70000, &f) == -1); // a server's frame is not masked
            bytes_free(&b), bytes_free(&server), free(data);
        }
        WsFrame f;
        CHECK(ws_frame_read("\x82\x7f\xff\xff\xff\xff\xff\xff\xff\xff", 10, 1 << 20, &f) == -1); // a size beyond all memory
        CHECK(ws_frame_read("\x09\x00", 2, 100, &f) == -1);                                       // a ping in pieces
    }
    { // taking bytes from the front
        Bytes b = {0};
        bytes_add(&b, "abcdef", 6), bytes_drop(&b, 2);
        CHECK(b.len == 4 && !memcmp(b.p, "cdef", 4));
        bytes_drop(&b, 9);
        CHECK(b.len == 0);
        bytes_free(&b);
    }
    for (int i = 0; i < 300000; i++) { // noise, in a block of just its size so that the sanitizer sees any step outside
        const size_t n = roll() % 40;
        uint8_t *p = malloc(n ? n : 1);
        for (size_t k = 0; k < n; k++) p[k] = (uint8_t)roll();
        if (n > 8 && i % 2) p[3] |= 0x80, p[4] = (uint8_t)(roll() % 40), p[5] = p[6] = p[7] = 0;
        SteamPacket s;
        WsFrame f;
        PbField g;
        if (steam_packet_read(p, n, &s)) CHECK(s.body >= p && s.body + s.n == p + n);
        const long took = ws_frame_read(p, n, 1000, &f);
        CHECK(took <= (long)n);
        if (took > 0) CHECK(f.p + f.n == p + took);
        PbIn in = pb_in(p, n);
        while (pb_next(&in, &g)) CHECK(g.type != 2 || g.p + g.n <= p + n);
        free(p);
    }
    printf("steam_wire_test: ok\n");
    return 0;
}
