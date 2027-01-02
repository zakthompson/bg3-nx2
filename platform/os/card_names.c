// See card_names.h.
#include "card_names.h"
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
// A letter begins with one of the first 21 signs if it has three characters, with one of the next 9 if four, with a-z if two
enum { NAME = 256, SIGNS = 56, FOUR = 21, TWO = 30, LATIN = 0x250 - 0x80, TWOS = (SIGNS - TWO) * SIGNS }; // NAME: the card's longest name and its end
static const char sign[] = "0123456789!#$&()+,-;@=[]^_`{}~abcdefghijklmnopqrstuvwxyz"; // all that a card allows, and the case doesn't count there

static int letter(const char *s, size_t n, uint32_t *c) { // the length of a letter in UTF-8, 0: none
    const uint8_t *p = (const uint8_t *)s;
    const int more = p[0] < 0x80 ? 0 : p[0] >= 0xc2 && p[0] < 0xe0 ? 1 : p[0] >= 0xe0 && p[0] < 0xf0 ? 2 : p[0] >= 0xf0 && p[0] < 0xf5 ? 3 : -1;
    if (more < 0 || (size_t)more >= n) return 0;
    *c = more ? p[0] & (0x3f >> more) : p[0];
    for (int i = 1; i <= more; i++) { if ((p[i] & 0xc0) != 0x80) return 0; *c = *c << 6 | (p[i] & 0x3f); }
    if ((more == 2 && *c < 0x800) || (more == 3 && *c < 0x10000) || (*c >= 0xd800 && *c < 0xe000)) return 0;
    return more + 1;
}
static size_t put_letter(char *o, uint32_t c) {
    if (c < 0x800) return o[0] = (char)(0xc0 | c >> 6), o[1] = (char)(0x80 | (c & 0x3f)), 2;
    if (c < 0x10000) return o[0] = (char)(0xe0 | c >> 12), o[1] = (char)(0x80 | (c >> 6 & 0x3f)), o[2] = (char)(0x80 | (c & 0x3f)), 3;
    return o[0] = (char)(0xf0 | c >> 18), o[1] = (char)(0x80 | (c >> 12 & 0x3f)), o[2] = (char)(0x80 | (c >> 6 & 0x3f)), o[3] = (char)(0x80 | (c & 0x3f)), 4;
}
static int value(char c) { const char *at = c ? strchr(sign, c) : NULL; return at ? (int)(at - sign) : -1; }

// 0: isn't UTF-8, or too long for the card
static size_t coded(const char *s, size_t n, char out[NAME]) {
    size_t o = 0;
    bool in = false;
    for (size_t i = 0; i < n;) {
        uint32_t c = 0;
        const int l = letter(s + i, n - i, &c);
        if (!l || o + 6 > NAME - 1) return 0; // 6: an end, and a % or the longest letter and its end
        i += (size_t)l;
        if (in != (c >= 0x80)) out[o++] = '%', in = !in;
        if (c == '%') out[o++] = '%';
        if (c < 0x80) { out[o++] = (char)c; continue; }
        const uint32_t two = c < 0x250 ? c - 0x80 : c >= 0x370 ? c - 0x370 + LATIN : TWOS;
        uint32_t of = SIGNS;
        if (two < TWOS) c = two + TWO * of;
        else if (of *= SIGNS, c >= 0x10000) of *= SIGNS, c += FOUR * of - 0x10000;
        for (; of; of /= SIGNS) out[o++] = sign[c / of % SIGNS];
    }
    if (in) out[o++] = '%';
    return out[o] = 0, o;
}
static bool plain(const char *s, size_t n) { for (size_t i = 0; i < n; i++) if ((uint8_t)s[i] >= 0x80) return false; return true; }
// How much of a file's name is the end of its folder's, if the rest is an ending and there is something to gain
static size_t same(const char *s, size_t n, const char *folder, size_t fn) {
    size_t at = fn;
    while (at > 1 && (folder[at - 1] != '_' || folder[at - 2] != '_')) at--;
    const size_t l = fn - at;
    return at > 1 && n > l && s[l] == '.' && !memcmp(s, folder + at, l) && !plain(s, l) && plain(s + l, n - l) && !memchr(s + l, '%', n - l) ? l : 0;
}
static size_t on_card(const char *s, size_t n, const char *folder, size_t fn, char out[NAME]) {
    const size_t l = same(s, n, folder, fn);
    if (!l) return coded(s, n, out);
    if (n >= NAME || 3 + n - l >= NAME) return 0;
    memcpy(out, "%=%", 3), memcpy(out + 3, s + l, n - l);
    return out[3 + n - l] = 0, 3 + n - l;
}
// What a name on the card means. 0: just itself
static size_t meant(const char *s, size_t n, const char *folder, size_t fn, char out[NAME]) {
    size_t o = 0;
    if (n >= NAME || !memchr(s, '%', n) || !plain(s, n)) return 0;
    if (n > 3 && !memcmp(s, "%=%", 3)) {
        size_t at = fn;
        while (at > 1 && (folder[at - 1] != '_' || folder[at - 2] != '_')) at--;
        if (fn - at + n - 3 >= NAME) return 0;
        memcpy(out, folder + at, fn - at), memcpy(out + (fn - at), s + 3, n - 3), o = fn - at + n - 3;
        return same(out, o, folder, fn) ? o : 0;
    }
    for (size_t i = 0; i < n;) {
        if (s[i] != '%') { out[o++] = s[i++]; continue; }
        if (++i < n && s[i] == '%') { out[o++] = '%', i++; continue; }
        for (; i < n && s[i] != '%';) {
            const int a = value(s[i]), l = a < 0 ? 0 : a < FOUR ? 3 : a < TWO ? 4 : 2;
            uint32_t c = (uint32_t)(a < FOUR ? a : a < TWO ? a - FOUR : a - TWO);
            if (!l || i + (size_t)l > n) return 0;
            for (int k = 1; k < l; k++) { const int v = value(s[i + (size_t)k]); if (v < 0) return 0; c = c * SIGNS + (uint32_t)v; }
            c += l == 4 ? 0x10000 : l == 3 ? 0 : c < LATIN ? 0x80 : 0x370 - LATIN;
            if (c < 0x80 || c > 0x10ffff || (l == 3 && c > 0xffff)) return 0; // so a name never gets longer than it is on the card
            o += put_letter(out + o, c), i += (size_t)l;
        }
        if (i++ >= n) return 0;
    }
    // Only if the real name would be written just so; anything else is a file that somebody has called that
    char again[NAME];
    if (plain(out, o) && !meant(out, o, folder, fn, again)) return 0;
    return on_card(out, o, folder, fn, again) == n && !memcmp(again, s, n) ? o : 0;
}

const char *card_path(const char *path, char *out, size_t size) {
    if (!path || (plain(path, strlen(path)) && !strchr(path, '%'))) return path;
    size_t o = 0, before = 0; // the name before this one: its folder
    for (const char *p = path, *folder = path;; p++) {
        const size_t n = strcspn(p, "/");
        char name[NAME];
        size_t l = n;
        const char *from = p;
        if (!plain(p, n) || meant(p, n, folder, before, name)) {
            if (!(l = on_card(p, n, folder, before, name))) return errno = ENAMETOOLONG, NULL;
            from = name;
        }
        if (o + l + 2 > size) return errno = ENAMETOOLONG, NULL;
        memcpy(out + o, from, l), o += l;
        if (n && !(n == 1 && *p == '.')) folder = p, before = n;
        if (!*(p += n)) return out[o] = 0, out;
        out[o++] = '/';
    }
}
void card_name_read(char *name, const char *folder) {
    char real[NAME];
    const size_t n = meant(name, strlen(name), folder ? folder : "", folder ? strlen(folder) : 0, real);
    if (n) memcpy(name, real, n), name[n] = 0;
}
