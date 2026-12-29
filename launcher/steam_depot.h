// The game's own files, from Steam's content servers, for an account that owns the game: the key to a depot (a set of files), the list
// of its files, and their pieces of about 1 MB, which come encrypted and packed. Changes nothing at Steam.
#pragma once
#include "steam_net.h"
#define DEPOT_PIECE_MOST (4 << 20) // they are at most 1 MB so far
typedef struct { uint8_t sha[20]; uint32_t check, size, packed; uint64_t at; } DepotPiece; // at: where in the file it belongs
typedef struct { char name[200]; uint64_t size; uint8_t sha[20]; bool folder; DepotPiece *pieces; size_t n; } DepotFile; // name: with "/"
typedef struct { DepotFile *files; size_t n; DepotPiece *pieces; size_t piece_count; uint32_t depot; uint64_t manifest; } DepotList;
bool depot_key(SteamLine *s, uint32_t app, uint32_t depot, uint8_t key[32]); // false: Steam doesn't give it to this account, for one
int depot_servers(SteamLine *s, char hosts[][128], int most);                // the best first
// The list of exactly this version of a depot (Steam calls the version a manifest)
bool depot_list(SteamLine *s, uint32_t app, uint32_t depot, uint64_t manifest, const uint8_t key[32], const char *host, DepotList *out);
bool depot_list_read(const Bytes *came, uint32_t depot, uint64_t manifest, const uint8_t key[32], DepotList *out);
void depot_list_free(DepotList *l);
void depot_piece_path(uint32_t depot, const DepotPiece *p, char path[80]);
// Decrypts (in place), unpacks and checks a piece that came. true: `out` holds its p->size bytes, and they are the right ones
bool depot_piece_open(Bytes *came, const uint8_t key[32], const DepotPiece *p, uint8_t *out);
// AES-256 as Steam uses it: the first 16 bytes hold the start value. Returns where the plain text begins in p, and its length; NULL: broken
uint8_t *depot_decrypt(uint8_t *p, size_t n, const uint8_t key[32], size_t *length);
