// A connection to Steam: one of its servers, over an encrypted WebSocket (steam_wire.h), used by one thread.
#pragma once
#include "steam_wire.h"
typedef struct SteamLine SteamLine;
SteamLine *steam_open(char *error, size_t cap); // NULL: error says why
void steam_close(SteamLine *s);
const char *steam_error(const SteamLine *s);     // what went wrong last, for the player; never holds a token
// Calls a method and waits for its answer. Returns Steam's result (1: fine) or -1 if the line failed. `answer` starts empty.
int steam_call(SteamLine *s, const char *method, const Bytes *ask, Bytes *answer, int seconds);
// Signs in with what an earlier QR sign-in left. Result as above.
int steam_logon(SteamLine *s, const char *account, uint64_t steamid, const char *token);
bool steam_idle(SteamLine *s); // now and then while nothing is asked: keeps the line alive. false: it is gone
