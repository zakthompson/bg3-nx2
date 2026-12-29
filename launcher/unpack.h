// Unpacks what Steam's content servers send: a list as a zip, and pieces with LZMA ("VZ"), Zstandard ("VSZ") or as a zip.
#pragma once
#include "steam_wire.h"
bool unzip_first(const uint8_t *p, size_t n, size_t most, Bytes *out);           // the first file in a zip
bool unpack_piece(const uint8_t *p, size_t n, uint8_t *out, size_t size); // exactly `size` bytes, or false
