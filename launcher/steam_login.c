// See steam_login.h.
#include "steam_login.h"
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void steam_key_wipe(SteamKey *key) { for (volatile char *p = (char *)key, *end = p + sizeof *key; p < end; p++) *p = 0; }

// The token is a JWT: three parts in base64url with dots between them; the second is JSON with "sub":"<SteamID>"
bool steam_token_owner(const char *token, uint64_t *steamid) {
    const char *p = strchr(token, '.');
    const char *end = p ? strchr(++p, '.') : NULL;
    if (!end || end - p > 2000) return false;
    char text[1504];
    size_t n = 0;
    uint32_t bits = 0;
    int have = 0;
    for (; p < end; p++) {
        const char c = *p;
        const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '-' ? 62 : c == '_' ? 63 : -1;
        if (v < 0) return false;
        bits = bits << 6 | (uint32_t)v, have += 6;
        if (have >= 8) have -= 8, text[n++] = (char)(bits >> have);
    }
    text[n] = 0;
    const char *sub = strstr(text, "\"sub\"");
    if (!sub) return false;
    sub += 5;
    while (*sub == ' ' || *sub == ':') sub++;
    if (*sub++ != '"') return false;
    const size_t digits = strspn(sub, "0123456789");
    if (digits != 17 || sub[17] != '"') return false; // every SteamID of a person has 17
    *steamid = strtoull(sub, NULL, 10);
    return true;
}

static bool line_ok(const char *t) { return *t && !strpbrk(t, "\r\n"); }
bool steam_key_write(const char *path, const SteamKey *key) {
    char part[512];
    if (!line_ok(key->account) || !line_ok(key->token) || !key->steamid || snprintf(part, sizeof part, "%s.new", path) >= (int)sizeof part) return false;
    unlink(part);
    int fd = open(part, O_WRONLY | O_CREAT | O_EXCL, 0600); // for nobody else, where the card knows such a thing
    FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!f) { if (fd >= 0) close(fd); return false; }
    bool ok = fprintf(f, "%s\n%" PRIu64 "\n%s\n%" PRIu64 "\n", key->account, key->steamid, key->token, key->client) > 0;
    ok = !fflush(f) && !fsync(fd) && ok;
    ok = !fclose(f) && ok;
    if (ok && rename(part, path)) ok = !unlink(path) && !rename(part, path); // the console's rename doesn't replace
    if (!ok) unlink(part);
    return ok;
}
bool steam_key_read(const char *path, SteamKey *key) {
    char number[32] = "", client[32] = "";
    uint64_t owner = 0;
    steam_key_wipe(key);
    FILE *f = fopen(path, "r");
    if (!f) return false;
    setvbuf(f, NULL, _IONBF, 0); // no copy of the token stays in a buffer
    bool ok = fgets(key->account, sizeof key->account, f) && fgets(number, sizeof number, f) && fgets(key->token, sizeof key->token, f);
    if (ok && fgets(client, sizeof client, f) && strchr(client, '\n')) key->client = strtoull(client, NULL, 10);
    fclose(f);
    char *texts[] = {key->account, number, key->token};
    for (int i = 0; ok && i < 3; i++) {
        const size_t n = strcspn(texts[i], "\n");
        ok = n && texts[i][n] == '\n'; // a line that is cut off is no key
        texts[i][n] = 0;
    }
    if (ok) key->steamid = strtoull(number, NULL, 10), ok = steam_token_owner(key->token, &owner) && owner == key->steamid;
    if (!ok) steam_key_wipe(key);
    return ok;
}
bool steam_key_forget(const char *path) {
    char part[512];
    if (snprintf(part, sizeof part, "%s.new", path) < (int)sizeof part) unlink(part);
    return !unlink(path) || access(path, F_OK);
}

#define DEVICE "Switch 2" // the name the player sees when confirming, and later in Steam's list of devices
bool steam_signin_begin(SteamLine *s, SteamSignIn *in) {
    Bytes device = {0}, ask = {0}, answer = {0};
    *in = (SteamSignIn){.every = 5};
    pb_str(&device, 1, DEVICE), pb_u64(&device, 2, 1); // 1: as Steam's own program, the kind that can use the cloud
    pb_bytes(&ask, 3, device.p, device.len), pb_str(&ask, 4, "Client");
    ask.failed |= device.failed;
    bool ok = steam_call(s, "Authentication.BeginAuthSessionViaQR#1", &ask, &answer, 20) == 1;
    PbIn p = pb_in(answer.p, answer.len);
    for (PbField f; ok && pb_next(&p, &f);) {
        if (f.field == 1 && f.type == 0) in->client = f.v;
        else if (f.field == 2) ok = pb_text(&f, in->url, sizeof in->url);
        else if (f.field == 3 && f.type == 2 && f.n <= sizeof in->request) memcpy(in->request, f.p, f.n), in->request_len = f.n;
        else if (f.field == 4 && f.type == 5) {
            const uint32_t bits = (uint32_t)f.v;
            float every;
            memcpy(&every, &bits, 4);
            if (every >= 1 && every <= 30) in->every = every;
        }
    }
    bytes_free(&device), bytes_free(&ask), bytes_free(&answer);
    return ok && !p.bad && in->client && in->request_len && !strncmp(in->url, "https://s.team/", 15);
}
// What an answer to the question "confirmed yet?" says
static int poll_read(const Bytes *answer, SteamSignIn *in, SteamKey *key) {
    PbIn p = pb_in(answer->p, answer->len);
    bool ok = true;
    steam_key_wipe(key);
    for (PbField f; pb_next(&p, &f);) {
        if (f.field == 1 && f.type == 0 && f.v) in->client = f.v;
        else if (f.field == 2) {
            char url[sizeof in->url];
            if (pb_text(&f, url, sizeof url) && !strncmp(url, "https://s.team/", 15)) memcpy(in->url, url, sizeof url);
        } else if (f.field == 3) ok &= pb_text(&f, key->token, sizeof key->token);
        else if (f.field == 6) ok &= pb_text(&f, key->account, sizeof key->account);
    }
    if (p.bad || !ok) { steam_key_wipe(key); return -1; }
    if (!key->token[0]) return 0;
    if (key->account[0] && steam_token_owner(key->token, &key->steamid)) return 1;
    steam_key_wipe(key);
    return -1;
}
int steam_signin_poll(SteamLine *s, SteamSignIn *in, SteamKey *key) {
    Bytes ask = {0}, answer = {0};
    pb_u64(&ask, 1, in->client), pb_bytes(&ask, 2, in->request, in->request_len);
    const int result = steam_call(s, "Authentication.PollAuthSessionStatus#1", &ask, &answer, 20);
    const int state = result == 1 ? poll_read(&answer, in, key) : -1;
    if (state == 1) key->client = in->client;
    bytes_free(&ask), bytes_free(&answer);
    return state;
}
