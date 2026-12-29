// A connection to Steam: one of its servers, over an encrypted WebSocket (steam_wire.h), used by one thread.
#pragma once
#include "steam_wire.h"
typedef struct SteamLine SteamLine;
// NULL: error says why. As soon as *stop is true, everything here returns within about half a second (NULL: never).
// Another thread sets it, with steam_stop: C and this console's C++ have no atomic type in common
static inline void steam_stop(bool *stop) { __atomic_store_n(stop, true, __ATOMIC_RELEASE); }
static inline bool steam_stopped(const bool *stop) { return stop && __atomic_load_n(stop, __ATOMIC_ACQUIRE); }
SteamLine *steam_open(const bool *stop, char *error, size_t cap);
void steam_close(SteamLine *s);
const char *steam_error(const SteamLine *s);     // what went wrong last, for the player; never holds a token
// Calls a method and waits for its answer. Returns Steam's result (1: fine) or -1 if the line failed. `answer` starts empty.
int steam_call(SteamLine *s, const char *method, const Bytes *ask, Bytes *answer, int seconds);
// The older kind of question, a packet of its own instead of a method: `kind`, and the answer's kind. The result is in the answer itself. 1: one came
int steam_ask(SteamLine *s, uint32_t kind, uint32_t answer_kind, const Bytes *ask, Bytes *answer, int seconds);
// Signs in with what an earlier QR sign-in left. Result as above.
int steam_logon(SteamLine *s, const char *account, uint64_t steamid, const char *token);
// Fetches https://<host><path> with the given extra lines of the request ("Name: value"), at most `most` bytes
bool steam_fetch(SteamLine *s, const char *host, const char *path, char lines[][512], int count, size_t most, Bytes *out);
// Sends n bytes to https://<host><path>; method: "PUT" or "POST"
bool steam_send(SteamLine *s, const char *host, const char *path, char lines[][512], int count, const char *method, const void *p, size_t n);
// For the few words that close something properly: until switched back, `stop` isn't looked at
void steam_finish(SteamLine *s, bool on);
bool steam_idle(SteamLine *s); // now and then while nothing is asked: keeps the line alive. false: it is gone
// For many files from the same servers: keeps its connection. Used by one thread, needs no SteamLine
typedef struct SteamPipe SteamPipe;
SteamPipe *steam_pipe_open(const bool *stop);
bool steam_pipe_get(SteamPipe *p, const char *host, const char *path, size_t most, Bytes *out); // into `out` from its beginning
const char *steam_pipe_error(const SteamPipe *p);
void steam_pipe_close(SteamPipe *p);
