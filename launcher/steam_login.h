// Signing in to Steam with a QR code, and what is kept of it.
#pragma once
#include "steam_net.h"
// The key to the account: whoever has it can use the account like a signed-in Steam. It is kept in one file on the card, never logged,
// and sent to Steam only.
typedef struct { char account[80]; uint64_t steamid; char token[2048]; uint64_t client; } SteamKey; // client: the number of this sign-in, 0 if not known
bool steam_key_read(const char *path, SteamKey *key); // false: none, or a broken one
bool steam_key_write(const char *path, const SteamKey *key);
bool steam_key_forget(const char *path);              // true if it's gone
void steam_key_wipe(SteamKey *key);
bool steam_token_owner(const char *token, uint64_t *steamid);

typedef struct { uint64_t client; uint8_t request[64]; size_t request_len; float every; char url[256]; } SteamSignIn; // url: for the QR code
bool steam_signin_begin(SteamLine *s, SteamSignIn *in);
// 1: confirmed, `key` is filled. 0: not yet; the url may have changed. -1: over (no longer valid, or the line is gone)
int steam_signin_poll(SteamLine *s, SteamSignIn *in, SteamKey *key);
