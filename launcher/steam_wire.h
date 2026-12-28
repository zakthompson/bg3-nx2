// What goes over the line to Steam: protobuf fields, Steam's packets and WebSocket frames. No network in here.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Bytes being put together. If memory runs out, or a size is too large, `failed` stays set and nothing more is added.
typedef struct { uint8_t *p; size_t len, cap; bool failed; } Bytes;
void bytes_add(Bytes *b, const void *p, size_t n);
void bytes_drop(Bytes *b, size_t n); // the first n away
void bytes_free(Bytes *b);           // also overwrites them: tokens pass through here

void pb_u64(Bytes *b, uint32_t field, uint64_t v);
void pb_fixed32(Bytes *b, uint32_t field, uint32_t v);
void pb_fixed64(Bytes *b, uint32_t field, uint64_t v);
void pb_bytes(Bytes *b, uint32_t field, const void *p, size_t n);
void pb_str(Bytes *b, uint32_t field, const char *s);

typedef struct { const uint8_t *p, *end; bool bad; } PbIn;
typedef struct { uint32_t field, type; uint64_t v; const uint8_t *p; size_t n; } PbField; // v: numbers (types 0, 1, 5); p, n: type 2
PbIn pb_in(const void *p, size_t n);
bool pb_next(PbIn *in, PbField *f);                   // false at the end, or at something broken (in->bad)
bool pb_text(const PbField *f, char *to, size_t cap); // the whole text or, if it doesn't fit or holds a zero, false and ""

enum { STEAM_MULTI = 1, STEAM_REPLY = 147, STEAM_CALL = 151, STEAM_HEARTBEAT = 703, STEAM_LOGON_REPLY = 751, STEAM_LOGGED_OFF = 757,
       STEAM_LOGON = 5514, STEAM_CALL_SIGNED_OUT = 9804, STEAM_HELLO = 9805 };
#define STEAM_NO_JOB UINT64_MAX
typedef struct { uint32_t kind; uint64_t steamid, job; int32_t session, result; const uint8_t *body; size_t n; } SteamPacket;
// `job` is the asker's number, which comes back in the answer. `method` (NULL: none) such as "Cloud.GetAppFileChangelist#1"
void steam_packet(Bytes *to, uint32_t kind, uint64_t steamid, int32_t session, uint64_t job, const char *method, const Bytes *body);
bool steam_packet_read(const void *p, size_t n, SteamPacket *out); // out->body points into p

enum { WS_MORE = 0, WS_TEXT = 1, WS_BINARY = 2, WS_CLOSE = 8, WS_PING = 9, WS_PONG = 10 };
typedef struct { int op; bool last; const uint8_t *p; size_t n; } WsFrame;
void ws_frame(Bytes *to, int op, uint32_t mask, const void *p, size_t n); // one whole frame as a client sends it
// The first frame of a stream: how many bytes it takes, 0 if it isn't all there yet, -1 if it breaks the rules or is larger than `most`
long ws_frame_read(const void *p, size_t n, size_t most, WsFrame *f);
