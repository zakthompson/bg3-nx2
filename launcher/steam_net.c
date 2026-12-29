// See steam_net.h. After JavaSteam (MIT), written anew for libcurl: its own WebSocket is too new for the console's.
#include "steam_net.h"
#include <curl/curl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <zlib.h>
#ifdef __SWITCH__
void randomGet(void *to, size_t n); // of libnx; its header has names that clash with ours
#else
#define randomGet arc4random_buf
#endif

#define MOST (32u << 20) // no message is larger
struct SteamLine {
    CURL *curl;
    Bytes in, whole; // what has come and isn't read yet; a message that comes in several frames
    uint64_t steamid, job;
    int32_t session;
    int beat; // seconds between two signs of life, 0: not signed in
    time_t last_beat;
    bool gone;
    const bool *stop, *put_by;
    char error[200];
    // What is being waited for: the answer to call `job`, or one kind of packet
    uint32_t want;
    bool have;
    int result;
    Bytes *answer;
};

static time_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec; }
__attribute__((format(printf, 2, 3))) static bool fail(SteamLine *s, const char *format, ...) {
    va_list a;
    va_start(a, format), vsnprintf(s->error, sizeof s->error, format, a), va_end(a);
    s->gone = true;
    return false;
}
const char *steam_error(const SteamLine *s) { return s->error; }
void steam_finish(SteamLine *s, bool on) {
    if (on && s->stop) s->put_by = s->stop, s->stop = NULL;
    else if (!on && s->put_by) s->stop = s->put_by, s->put_by = NULL;
}

static bool send_all(SteamLine *s, const Bytes *b) {
    if (b->failed) return fail(s, "out of memory");
    for (size_t at = 0; at < b->len;) {
        size_t n = 0;
        CURLcode c = curl_easy_send(s->curl, b->p + at, b->len - at, &n);
        if (c == CURLE_AGAIN) {
            curl_socket_t fd;
            curl_easy_getinfo(s->curl, CURLINFO_ACTIVESOCKET, &fd);
            if (poll(&(struct pollfd){fd, POLLOUT, 0}, 1, 10000) <= 0) return fail(s, "Steam takes nothing more");
        } else if (c) return fail(s, "sending to Steam failed: %s", curl_easy_strerror(c));
        at += n;
    }
    return true;
}
// Waits up to so long for more bytes. false only if the line is gone
static bool receive(SteamLine *s, int ms) {
    uint8_t t[16384];
    for (int turn = 0; turn < 2; turn++) {
        size_t n = 0;
        CURLcode c = curl_easy_recv(s->curl, t, sizeof t, &n);
        if (c == CURLE_OK) {
            if (!n) return fail(s, "Steam closed the connection");
            bytes_add(&s->in, t, n);
            return !s->in.failed || fail(s, "out of memory");
        }
        if (c != CURLE_AGAIN) return fail(s, "reading from Steam failed: %s", curl_easy_strerror(c));
        if (turn) break;
        curl_socket_t fd;
        curl_easy_getinfo(s->curl, CURLINFO_ACTIVESOCKET, &fd);
        poll(&(struct pollfd){fd, POLLIN, 0}, 1, ms);
    }
    return true;
}
static bool send_frame(SteamLine *s, int op, const void *p, size_t n) {
    Bytes b = {0};
    uint32_t mask;
    randomGet(&mask, sizeof mask);
    ws_frame(&b, op, mask, p, n);
    bool ok = send_all(s, &b);
    bytes_free(&b);
    return ok;
}
static bool send_packet(SteamLine *s, uint32_t kind, uint64_t job, const char *method, const Bytes *body) {
    Bytes b = {0};
    steam_packet(&b, kind, s->steamid, s->session, job, method, body);
    bool ok = b.failed ? fail(s, "out of memory") : send_frame(s, WS_BINARY, b.p, b.len);
    bytes_free(&b);
    return ok;
}

static bool take(SteamLine *s, const uint8_t *p, size_t n, int depth);
// Several packets in one, each with its size before it, mostly packed with gzip
static bool take_several(SteamLine *s, const SteamPacket *m, int depth) {
    PbIn in = pb_in(m->body, m->n);
    uint64_t size = 0;
    const uint8_t *p = NULL;
    size_t n = 0;
    for (PbField f; pb_next(&in, &f);)
        if (f.field == 1 && f.type == 0) size = f.v;
        else if (f.field == 2 && f.type == 2) p = f.p, n = f.n;
    if (in.bad || size > MOST || depth > 3) return fail(s, "an answer from Steam can't be read");
    uint8_t *open = NULL;
    if (size) {
        z_stream z = {.next_in = (Bytef *)(uintptr_t)p, .avail_in = (uInt)n};
        open = malloc(size);
        bool ok = open && inflateInit2(&z, 15 + 16) == Z_OK;
        if (ok) {
            z.next_out = open, z.avail_out = (uInt)size;
            ok = inflate(&z, Z_FINISH) == Z_STREAM_END && !z.avail_out;
            inflateEnd(&z);
        }
        if (!ok) { free(open); return fail(s, "an answer from Steam can't be unpacked"); }
        p = open, n = size;
    }
    bool ok = true;
    while (ok && n) {
        const size_t one = n < 4 ? SIZE_MAX : (size_t)p[0] | (size_t)p[1] << 8 | (size_t)p[2] << 16 | (size_t)p[3] << 24;
        if (n < 4 || one > n - 4) { ok = fail(s, "an answer from Steam can't be read"); break; }
        ok = take(s, p + 4, one, depth + 1);
        p += 4 + one, n -= 4 + one;
    }
    free(open);
    return ok;
}
static bool take(SteamLine *s, const uint8_t *p, size_t n, int depth) {
    SteamPacket m;
    if (!steam_packet_read(p, n, &m)) return true; // the old kind without a protobuf head: nothing we ask for
    if (m.kind == STEAM_MULTI) return take_several(s, &m, depth);
    if (m.kind == STEAM_LOGGED_OFF) return fail(s, "Steam has ended the session");
    if (s->have || m.kind != s->want || (m.kind == STEAM_REPLY && m.job != s->job)) return true;
    if (m.kind == STEAM_LOGON_REPLY && m.steamid) s->steamid = m.steamid, s->session = m.session;
    s->have = true, s->result = m.result;
    if (s->answer) bytes_add(s->answer, m.body, m.n);
    return !s->answer || !s->answer->failed || fail(s, "out of memory");
}
// Reads all whole frames that have come
static bool read_frames(SteamLine *s) {
    size_t at = 0;
    bool ok = true;
    while (ok) {
        WsFrame f;
        long n = ws_frame_read(s->in.p + at, s->in.len - at, MOST, &f);
        if (!n) break;
        if (n < 0) { ok = fail(s, "Steam sent something unreadable"); break; }
        if (f.op == WS_PING) ok = send_frame(s, WS_PONG, f.p, f.n);
        else if (f.op == WS_CLOSE) ok = fail(s, "Steam closed the connection");
        else if (f.op <= WS_BINARY) {
            if (f.last && !s->whole.len) ok = take(s, f.p, f.n, 0);
            else {
                bytes_add(&s->whole, f.p, f.n);
                if (s->whole.failed || s->whole.len > MOST) ok = fail(s, "an answer from Steam is too large");
                else if (f.last) ok = take(s, s->whole.p, s->whole.len, 0), s->whole.len = 0;
            }
        }
        at += (size_t)n;
    }
    if (at) bytes_drop(&s->in, at);
    return ok;
}
static bool beat(SteamLine *s) {
    if (steam_stopped(s->stop)) return fail(s, "stopped");
    if (!s->beat || now() - s->last_beat < s->beat) return true;
    s->last_beat = now();
    return send_packet(s, STEAM_HEARTBEAT, STEAM_NO_JOB, NULL, NULL);
}
bool steam_idle(SteamLine *s) { return !s->gone && beat(s) && receive(s, 0) && read_frames(s); }

static int wait_for(SteamLine *s, int seconds) {
    const time_t end = now() + seconds;
    while (!s->have) {
        if (now() > end) { fail(s, "no answer from Steam"); break; }
        if (!beat(s) || !receive(s, 500) || !read_frames(s)) break;
    }
    s->want = 0, s->answer = NULL;
    return s->have ? s->result : -1;
}
int steam_call(SteamLine *s, const char *method, const Bytes *ask, Bytes *answer, int seconds) {
    if (s->gone) return -1;
    s->job++, s->want = STEAM_REPLY, s->have = false, s->answer = answer;
    if (!send_packet(s, s->session ? STEAM_CALL : STEAM_CALL_SIGNED_OUT, s->job, method, ask)) return -1;
    return wait_for(s, seconds);
}
int steam_ask(SteamLine *s, uint32_t kind, uint32_t answer_kind, const Bytes *ask, Bytes *answer, int seconds) {
    if (s->gone) return -1;
    s->want = answer_kind, s->have = false, s->answer = answer;
    if (!send_packet(s, kind, ++s->job, NULL, ask)) return -1;
    return wait_for(s, seconds) == -1 ? -1 : 1;
}
#define PROTOCOL 65581
int steam_logon(SteamLine *s, const char *account, uint64_t steamid, const char *token) {
    if (s->gone) return -1;
    Bytes ask = {0}, answer = {0}, address = {0};
    // Steam tells the sessions of an account apart by this number (by its name an address in the home network, disguised). A new session
    // with the same number ends the older one: another of the player's computers must not be thrown out by us
    uint32_t own;
    randomGet(&own, sizeof own);
    pb_fixed32(&address, 1, own), pb_u64(&ask, 2, own), pb_bytes(&ask, 11, address.p, address.len);
    ask.failed |= address.failed, bytes_free(&address);
    pb_u64(&ask, 1, PROTOCOL), pb_str(&ask, 6, "english"), pb_u64(&ask, 8, 1), pb_str(&ask, 50, account), pb_u64(&ask, 102, 1), pb_str(&ask, 108, token);
    s->steamid = steamid, s->want = STEAM_LOGON_REPLY, s->have = false, s->answer = &answer;
    int result = ask.failed ? -1 : send_packet(s, STEAM_LOGON, STEAM_NO_JOB, NULL, &ask) ? wait_for(s, 30) : -1;
    if (result != -1) { // the answer itself holds the result and how often a sign of life is due
        result = 2;
        PbIn in = pb_in(answer.p, answer.len);
        for (PbField f; pb_next(&in, &f);)
            if (f.field == 1 && f.type == 0) result = (int)f.v;
            else if (f.field == 3 && f.type == 0 && f.v > 0 && f.v < 3600) s->beat = (int)f.v, s->last_beat = now();
        if (result != 1) snprintf(s->error, sizeof s->error, "Steam refused the sign-in (%d)", result), s->beat = 0;
    }
    bytes_free(&ask), bytes_free(&answer);
    return result;
}

typedef struct { Bytes *to; size_t most; } Keep;
static size_t keep(char *p, size_t one, size_t n, void *to) {
    Keep *k = to;
    if (one * n > k->most || k->to->len > k->most - one * n) return 0;
    bytes_add(k->to, p, one * n);
    return k->to->failed ? 0 : one * n;
}
static int progress(void *stop, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) { (void)a, (void)b, (void)c, (void)d; return steam_stopped(stop); }
static CURL *begin(const char *url, const bool *stop) {
    CURL *c = curl_easy_init();
    if (!c) return NULL;
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
    if (stop) {
        curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, progress);
        curl_easy_setopt(c, CURLOPT_XFERINFODATA, (void *)(uintptr_t)stop);
    }
    return c;
}
// The names of up to `most` servers that speak WebSocket. A small answer of a known form: "endpoint":"<name:port>" ... "type":"websockets"
static int servers(char names[][128], int most, const bool *stop, char *error, size_t cap) {
    Bytes b = {0};
    CURL *c = begin("https://api.steampowered.com/ISteamDirectory/GetCMListForConnect/v1/?cellid=0&maxcount=20&cmtype=websockets&format=json", stop);
    CURLcode r = CURLE_FAILED_INIT;
    int n = 0;
    if (c) {
        curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
        curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, keep);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, (&(Keep){&b, 1 << 20}));
        r = curl_easy_perform(c);
        curl_easy_cleanup(c);
    }
    bytes_add(&b, "", 1);
    if (r) snprintf(error, cap, "Steam can't be reached: %s", curl_easy_strerror(r));
    else if (!b.failed) {
        for (const char *p = (char *)b.p; n < most && (p = strstr(p, "\"endpoint\":\""));) {
            p += 12;
            const size_t len = strcspn(p, "\"");
            const char *next = strstr(p, "\"endpoint\":\""), *type = strstr(p, "\"websockets\"");
            // only names as they should be: this becomes part of an address
            if (len && len < 128 && strspn(p, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:") >= len && type && (!next || type < next))
                memcpy(names[n], p, len), names[n++][len] = 0;
        }
        if (!n) snprintf(error, cap, "Steam names no servers");
    }
    bytes_free(&b);
    return n;
}
static bool host_ok(const char *h) { return *h && strspn(h, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:") == strlen(h); }
// One request to a file server. method NULL: fetches into `out`; else sends p, and the answer is dropped
static bool transfer(SteamLine *s, const char *host, const char *path, char lines[][512], int count, const char *method, const void *p, size_t n, size_t most, Bytes *out) {
    Bytes none = {0};
    char url[2048];
    if (!host_ok(host) || *path != '/' ||
        snprintf(url, sizeof url, "https://%s%s", host, path) >= (int)sizeof url) { snprintf(s->error, sizeof s->error, "Steam names no usable address"); return false; }
    CURL *c = begin(url, s->stop);
    struct curl_slist *extra = NULL;
    CURLcode r = CURLE_OUT_OF_MEMORY;
    bool ok = c != NULL;
    for (int i = 0; ok && i < count; i++) {
        struct curl_slist *more = curl_slist_append(extra, lines[i]);
        if (more) extra = more; else ok = false;
    }
    if (ok && method) { // what curl would add by itself could spoil a signed request
        bool typed = false;
        for (int i = 0; i < count; i++) typed |= !strncasecmp(lines[i], "Content-Type:", 13);
        struct curl_slist *more = curl_slist_append(extra, "Expect:");
        if (more) extra = more, more = typed ? extra : curl_slist_append(extra, "Content-Type:");
        ok = more != NULL;
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, n ? p : "");
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)n);
        curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
        out = &none, most = 1 << 20;
    }
    if (ok) {
        curl_easy_setopt(c, CURLOPT_HTTPHEADER, extra);
        curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 100L); // a slow line is fine, one that stands still isn't
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, keep);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, (&(Keep){out, most}));
        r = curl_easy_perform(c);
    }
    if (c) curl_easy_cleanup(c);
    curl_slist_free_all(extra);
    bytes_free(&none);
    if (r) snprintf(s->error, sizeof s->error, "a file couldn't be %s: %s", method ? "sent" : "fetched", curl_easy_strerror(r));
    return !r;
}
bool steam_fetch(SteamLine *s, const char *host, const char *path, char lines[][512], int count, size_t most, Bytes *out) {
    return transfer(s, host, path, lines, count, NULL, NULL, 0, most, out);
}
bool steam_send(SteamLine *s, const char *host, const char *path, char lines[][512], int count, const char *method, const void *p, size_t n) {
    return transfer(s, host, path, lines, count, method, p, n, 0, NULL);
}
struct SteamPipe { CURL *curl; char error[200]; };
SteamPipe *steam_pipe_open(const bool *stop) {
    SteamPipe *p = calloc(1, sizeof *p);
    if (p && !(p->curl = begin("", stop))) free(p), p = NULL;
    if (!p) return NULL;
    curl_easy_setopt(p->curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(p->curl, CURLOPT_LOW_SPEED_LIMIT, 1000L);
    curl_easy_setopt(p->curl, CURLOPT_LOW_SPEED_TIME, 15L);
    curl_easy_setopt(p->curl, CURLOPT_WRITEFUNCTION, keep);
    return p;
}
bool steam_pipe_get(SteamPipe *p, const char *host, const char *path, size_t most, Bytes *out) {
    char url[2048];
    out->len = 0, out->failed = false;
    if (!host_ok(host) || *path != '/' || snprintf(url, sizeof url, "https://%s%s", host, path) >= (int)sizeof url) { snprintf(p->error, sizeof p->error, "no usable address"); return false; }
    curl_easy_setopt(p->curl, CURLOPT_URL, url);
    curl_easy_setopt(p->curl, CURLOPT_WRITEDATA, (&(Keep){out, most}));
    const CURLcode r = curl_easy_perform(p->curl);
    if (r) snprintf(p->error, sizeof p->error, "%s", curl_easy_strerror(r));
    return !r;
}
const char *steam_pipe_error(const SteamPipe *p) { return p->error; }
void steam_pipe_close(SteamPipe *p) { if (p) curl_easy_cleanup(p->curl), free(p); }
static bool greet(SteamLine *s, const char *name) {
    char url[160];
    snprintf(url, sizeof url, "https://%.127s", name);
    if (!(s->curl = begin(url, s->stop))) return fail(s, "out of memory");
    curl_easy_setopt(s->curl, CURLOPT_CONNECT_ONLY, 1L);
    curl_easy_setopt(s->curl, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
    CURLcode c = curl_easy_perform(s->curl);
    if (c) return fail(s, "Steam can't be reached: %s", curl_easy_strerror(c));
    uint8_t key[16];
    char text[25], ask[400];
    randomGet(key, sizeof key);
    static const char sign[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (int i = 0, o = 0; i < 16; i += 3) {
        const uint32_t v = (uint32_t)key[i] << 16 | (i < 15 ? (uint32_t)key[i + 1] << 8 | key[i + 2] : 0);
        for (int k = 0; k < 4; k++) text[o++] = i == 15 && k > 1 ? '=' : sign[v >> (18 - 6 * k) & 63];
    }
    text[24] = 0;
    const int n = snprintf(ask, sizeof ask, "GET /cmsocket/ HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n", name, text);
    if (!send_all(s, &(Bytes){.p = (uint8_t *)ask, .len = (size_t)n})) return false;
    for (const time_t end = now() + 15;;) {
        if (!beat(s) || !receive(s, 500)) return false;
        for (size_t i = 0; i + 4 <= s->in.len; i++)
            if (!memcmp(s->in.p + i, "\r\n\r\n", 4)) {
                if (s->in.len < 12 || memcmp(s->in.p, "HTTP/1.1 101", 12)) return fail(s, "a Steam server refused the connection");
                bytes_drop(&s->in, i + 4);
                Bytes hello = {0};
                pb_u64(&hello, 1, PROTOCOL);
                const bool ok = send_packet(s, STEAM_HELLO, STEAM_NO_JOB, NULL, &hello);
                bytes_free(&hello);
                return ok;
            }
        if (s->in.len > 16384 || now() > end) return fail(s, "a Steam server doesn't answer");
    }
}
SteamLine *steam_open(const bool *stop, char *error, size_t cap) {
    char names[4][128];
    const int n = servers(names, 4, stop, error, cap);
    for (int i = 0; i < n; i++) { // the next one if one is being serviced
        SteamLine *s = calloc(1, sizeof *s);
        if (!s) break;
        s->stop = stop;
        if (greet(s, names[i])) return s;
        snprintf(error, cap, "%s", s->error);
        steam_close(s);
    }
    return NULL;
}
void steam_close(SteamLine *s) {
    if (!s) return;
    if (s->curl) curl_easy_cleanup(s->curl);
    bytes_free(&s->in), bytes_free(&s->whole);
    free(s);
}
