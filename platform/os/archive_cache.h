// A cache for reading the game's archives (.pak), in place of the page cache that Linux has and the console hasn't.
#ifndef BG3_ARCHIVE_CACHE_H
#define BG3_ARCHIVE_CACHE_H
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

// Reads from the file itself. Returns the number of bytes, or -1.
typedef ssize_t (*ArchiveRead)(void *file, void *buf, size_t n, int64_t off);

// A number for this archive, always the same for the same path; -1 if it isn't an archive.
int archive_id(const char *path);
// Like pread. `size` is the file's.
ssize_t archive_read(int id, int64_t size, ArchiveRead from, void *file, void *buf, size_t n, int64_t off);
// One line about how well it works since the last call.
void archive_report(char *text, size_t size);
size_t archive_cache_taken(void); // bytes it holds
// Bytes read from the archives so far, not counting what the cache had.
uint64_t archive_bytes_read(void);
#endif
