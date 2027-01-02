// See steam_sync.h.
#include "steam_sync.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#define THERE "_SAVE_Public/" // in the cloud; on the card it is the folder `root`
enum { PATH = 1024, LARGEST = 256 << 20 };

void sync_list_free(SyncList *l) { free(l->f); *l = (SyncList){0}; }
void sync_plan_free(SyncPlan *p) { free(p->s); *p = (SyncPlan){0}; }
const SyncFile *sync_find(const SyncList *l, const char *name) {
    for (size_t i = 0; i < l->n; i++) if (!strcmp(l->f[i].name, name)) return &l->f[i];
    return NULL;
}
bool sync_add(SyncList *l, const char *name, const uint8_t sha[20], uint64_t size, uint64_t time) {
    SyncFile *f = (SyncFile *)(uintptr_t)sync_find(l, name);
    if (strlen(name) >= sizeof f->name) return false;
    if (!f) {
        if (l->n == l->room) {
            const size_t room = l->room ? l->room * 2 : 64;
            SyncFile *more = realloc(l->f, room * sizeof *more);
            if (!more) return false;
            l->f = more, l->room = room;
        }
        f = &l->f[l->n++];
        strcpy(f->name, name);
    }
    memcpy(f->sha, sha, 20), f->size = size, f->time = time;
    return true;
}

static bool is_save(const char *name) {
    const size_t n = strlen(name);
    return !strncmp(name, THERE "Savegames/", sizeof THERE "Savegames/" - 1) && n > 4 && !strcasecmp(name + n - 4, ".lsv") && cloud_name_ok(name);
}
static SyncWhat decide(const SyncFile *here, const CloudFile *there, const SyncFile *then) {
    if (here && there && !memcmp(here->sha, there->sha, 20)) return SYNC_SAME;
    const bool new_here = here && (!then || memcmp(here->sha, then->sha, 20)), new_there = there && (!then || memcmp(there->sha, then->sha, 20));
    if (here && there) return new_here && new_there ? SYNC_ASK : new_there ? SYNC_FETCH : SYNC_SEND;
    if (there) return new_there ? SYNC_FETCH : SYNC_LEAVE;
    return new_here ? SYNC_SEND : SYNC_LEAVE;
}
static uint64_t when(const SyncStep *s) { return s->there ? s->there->time : s->here->time; }
static int newest(const void *a, const void *b) {
    const uint64_t x = when(a), y = when(b);
    return x < y ? 1 : x > y ? -1 : strcmp(((const SyncStep *)a)->name, ((const SyncStep *)b)->name);
}
bool sync_plan(const SyncList *here, const CloudList *there, const SyncList *then, SyncPlan *out) {
    *out = (SyncPlan){0};
    if (!(out->s = calloc(here->n + there->n + 1, sizeof *out->s))) return false;
    for (size_t i = 0; i < there->n; i++) {
        const CloudFile *t = &there->files[i];
        if (t->deleted || !is_save(t->name)) continue;
        const SyncFile *h = sync_find(here, t->name);
        out->s[out->n++] = (SyncStep){t->name, h, t, decide(h, t, sync_find(then, t->name)), false};
    }
    const size_t both = out->n;
    for (size_t i = 0; i < here->n; i++) {
        const SyncFile *h = &here->f[i];
        bool known = false;
        for (size_t k = 0; k < both && !known; k++) known = out->s[k].here == h;
        if (!known) out->s[out->n++] = (SyncStep){h->name, h, NULL, decide(h, NULL, sync_find(then, h->name)), false};
    }
    qsort(out->s, out->n, sizeof *out->s, newest);
    return true;
}

static bool read_sum(const char *path, uint8_t sha[20], uint64_t *size) {
    FILE *f = fopen(path, "rb");
    struct stat st;
    if (!f) return false;
    bool ok = !fstat(fileno(f), &st) && st.st_size >= 0 && st.st_size <= LARGEST;
    uint8_t *p = ok ? malloc((size_t)st.st_size + 1) : NULL;
    const size_t n = p ? fread(p, 1, (size_t)st.st_size + 1, f) : 0;
    ok = p && !ferror(f) && n == (size_t)st.st_size;
    fclose(f);
    if (ok) sha1(p, n, sha), *size = n;
    free(p);
    return ok;
}
static bool walk(const char *root, char *path, int deep, const SyncList *then, SyncList *out) {
    DIR *d = opendir(path);
    if (!d) return deep == 0 && errno == ENOENT; // no saves yet
    const size_t n = strlen(path);
    bool ok = true;
    for (struct dirent *e; ok && (errno = 0, e = readdir(d));) {
        struct stat st;
        if (e->d_name[0] == '.') continue; // also what a Mac leaves on cards
        ok = snprintf(path + n, PATH - n, "/%s", e->d_name) < (int)(PATH - n) && !stat(path, &st);
        if (!ok) break;
        if (S_ISDIR(st.st_mode)) ok = deep >= 4 || walk(root, path, deep + 1, then, out);
        else {
            char name[PATH + 16];
            uint8_t sha[20];
            uint64_t size = (uint64_t)st.st_size;
            snprintf(name, sizeof name, THERE "%s", path + strlen(root) + 1);
            if (is_save(name)) {
                const SyncFile *t = sync_find(then, name);
                if (t && t->size == size && t->time == (uint64_t)st.st_mtime) memcpy(sha, t->sha, 20);
                else ok = read_sum(path, sha, &size);
                ok = ok && sync_add(out, name, sha, size, (uint64_t)st.st_mtime);
            }
        }
        path[n] = 0;
    }
    ok = ok && !errno;
    closedir(d);
    path[n] = 0;
    return ok;
}
bool sync_scan(const char *root, const SyncList *then, SyncList *out) {
    char path[PATH];
    *out = (SyncList){0};
    if (snprintf(path, sizeof path, "%s/Savegames", root) < PATH && walk(root, path, 0, then, out)) return true;
    sync_list_free(out);
    return false;
}

static bool folders(const char *path) { // all those above the file
    char t[PATH];
    struct stat st;
    if (snprintf(t, sizeof t, "%s", path) >= PATH) return false;
    char *p = strchr(t, '/'); // before it there is nothing, or the console's "sdmc:"
    for (p = p ? p + 1 : t; (p = strchr(p, '/')); *p++ = '/') {
        *p = 0;
        if (stat(t, &st) ? mkdir(t, 0777) != 0 : !S_ISDIR(st.st_mode)) return false;
    }
    return true;
}
// Where a version is kept: in a folder called like the beginning of its checksum. The save's own folder in that keeps its name, as card_names.h makes the path short by it
static bool copy_path(char out[PATH], const char *copies, const char *path, const uint8_t sha[20]) {
    const char *file = strrchr(path, '/') + 1, *folder = file - 1;
    while (folder > path && folder[-1] != '/') folder--;
    char tag[9];
    for (int i = 0; i < 4; i++) snprintf(tag + 2 * i, 3, "%02x", sha[i]);
    return snprintf(out, PATH, "%s/%s/%.*s/%s", copies, tag, (int)(file - 1 - folder), folder, file) < PATH && folders(out);
}
bool sync_keep(const char *copies, const char *name, const uint8_t sha[20], const Bytes *b) {
    char copy[PATH], part[PATH + 8];
    uint8_t sum[20];
    uint64_t size;
    struct stat st;
    if (!is_save(name) || b->failed || !copy_path(copy, copies, name, sha)) return false;
    if (!stat(copy, &st)) return read_sum(copy, sum, &size) && !memcmp(sum, sha, 20);
    snprintf(part, sizeof part, "%s.part", copy);
    FILE *o = fopen(part, "wb");
    if (!o) return false;
    bool ok = !b->len || fwrite(b->p, 1, b->len, o) == b->len;
    ok = !fclose(o) && ok && read_sum(part, sum, &size) && !memcmp(sum, sha, 20) && !rename(part, copy);
    if (!ok) unlink(part);
    return ok;
}
bool sync_put(const char *root, const char *copies, const CloudFile *f, const Bytes *b, const SyncFile *had, SyncFile *now) {
    char path[PATH], part[PATH + 8], copy[PATH];
    uint8_t sum[20];
    uint64_t size;
    struct stat st;
    if (!is_save(f->name) || b->failed || b->len != f->size) return false;
    if (snprintf(path, sizeof path, "%s/%s", root, f->name + sizeof THERE - 1) >= PATH) return false;
    snprintf(part, sizeof part, "%s.part", path);
    const bool there = !stat(path, &st);
    if (there != (had != NULL)) return false;
    if (there && (!read_sum(path, sum, &size) || memcmp(sum, had->sha, 20))) return false;
    if (!folders(path)) return false;
    FILE *o = fopen(part, "wb");
    if (!o) return false;
    bool ok = !b->len || fwrite(b->p, 1, b->len, o) == b->len;
    ok = !fclose(o) && ok && read_sum(part, sum, &size) && !memcmp(sum, f->sha, 20); // read back: cards fail
    if (ok && there) {
        ok = copy_path(copy, copies, path, had->sha);
        if (ok && !stat(copy, &st)) ok = read_sum(copy, sum, &size) && !memcmp(sum, had->sha, 20) && !unlink(path); // the same was kept once before
        else ok = ok && !rename(path, copy);
        if (ok && rename(part, path)) { ok = false; if (rename(copy, path)) return false; }
    } else if (ok) ok = !rename(part, path);
    if (!ok) return unlink(part), false;
    if (stat(path, &st)) return false;
    *now = (SyncFile){.size = f->size, .time = (uint64_t)st.st_mtime};
    strcpy(now->name, f->name), memcpy(now->sha, f->sha, 20);
    return true;
}

bool sync_load(const char *root, const SyncFile *f, Bytes *out) {
    char path[PATH];
    uint8_t part[1 << 14], sum[20];
    out->len = 0;
    if (!is_save(f->name) || f->size > LARGEST || snprintf(path, sizeof path, "%s/%s", root, f->name + sizeof THERE - 1) >= PATH) return false;
    FILE *in = fopen(path, "rb");
    if (!in) return false;
    for (size_t n; out->len <= f->size && (n = fread(part, 1, sizeof part, in));) bytes_add(out, part, n);
    const bool ok = !ferror(in) && !out->failed && out->len == f->size && out->len > 4 && !memcmp(out->p, "LSPK", 4);
    fclose(in);
    if (ok) sha1(out->p, out->len, sum);
    if (ok && !memcmp(sum, f->sha, 20)) return true;
    out->len = 0;
    return false;
}

// One line each: checksum, size, time, name
bool sync_comes_and_goes(const char *name) {
    if (!is_save(name)) return false;
    const char *file = strrchr(name, '/') + 1, *folder = file - 1;
    while (folder > name && folder[-1] != '/') folder--;
    const size_t n = strlen(file) - 4, f = (size_t)(file - 1 - folder);
    if (n <= 10 && strncmp(file, "AutoSave_", 9)) return false;
    if (n <= 9 || (strncmp(file, "QuickSave_", 10) && strncmp(file, "AutoSave_", 9))) return false;
    for (const char *d = strchr(file, '_') + 1; d < file + n; d++) if (*d < '0' || *d > '9') return false;
    return f > n + 2 && !strncmp(folder + f - n, file, n) && !strncmp(folder + f - n - 2, "__", 2); // <campaign>__QuickSave_7/QuickSave_7.lsv
}
bool sync_gone_add(const char *gone, const char *path) {
    static const char at[] = "/PlayerProfiles/Public/";
    const char *p = strstr(path, at);
    char line[700];
    if (!p || snprintf(line, sizeof line, THERE "%s", p + sizeof at - 1) >= (int)sizeof line || !is_save(line)) return false;
    if (sync_gone(gone, line)) return true;
    FILE *f = fopen(gone, "a");
    return f && (fprintf(f, "%s\n", line) > 0) + !fclose(f) == 2;
}
bool sync_gone(const char *gone, const char *name) {
    char line[700];
    bool found = false;
    FILE *f = gone ? fopen(gone, "r") : NULL;
    while (f && !found && fgets(line, sizeof line, f)) {
        const size_t n = strlen(line);
        found = n && line[n - 1] == '\n' && n - 1 == strlen(name) && !strncmp(line, name, n - 1); // a line without its end was cut off
    }
    if (f) fclose(f);
    return found;
}
bool sync_is_here(const char *root, const char *name) {
    char path[PATH];
    struct stat st;
    return !is_save(name) || snprintf(path, sizeof path, "%s/%s", root, name + sizeof THERE - 1) >= PATH || !stat(path, &st) || errno != ENOENT; // in doubt: yes
}
static bool plain(const char *s) { for (; *s; s++) if ((unsigned char)*s >= 0x80) return false; return true; }
bool sync_read(const char *path, SyncList *out) {
    char t[PATH], line[800];
    *out = (SyncList){0};
    FILE *f = fopen(path, "r");
    if (!f && snprintf(t, sizeof t, "%s.new", path) < PATH) f = fopen(t, "r"); // cut off between deleting and renaming
    if (!f) return errno == ENOENT;
    bool ok = true, end = false;
    while (ok && !end && fgets(line, sizeof line, f)) {
        unsigned long long size, time;
        uint8_t sha[20];
        int at = 0;
        line[strcspn(line, "\n")] = 0;
        if (!strcmp(line, "end names")) { end = true; break; }
        if (!strcmp(line, "end")) { // from before 0.2.0, which didn't find saves on the card whose names have letters outside ASCII: not deleted by the player
            size_t n = 0;
            for (size_t i = 0; i < out->n; i++) if (plain(out->f[i].name)) out->f[n++] = out->f[i];
            out->n = n, end = true;
            break;
        }
        for (int i = 0; ok && i < 20; i++) { unsigned v; ok = sscanf(line + 2 * i, "%2x", &v) == 1, sha[i] = (uint8_t)v; }
        ok = ok && sscanf(line + 40, " %llu %llu %n", &size, &time, &at) == 2 && at && is_save(line + 40 + at) && sync_add(out, line + 40 + at, sha, size, time);
    }
    fclose(f);
    if (!ok || !end) return sync_list_free(out), false;
    return true;
}
bool sync_write(const char *path, const SyncList *l) {
    char t[PATH];
    if (snprintf(t, sizeof t, "%s.new", path) >= PATH) return false;
    FILE *f = fopen(t, "w");
    if (!f) return false;
    for (size_t i = 0; i < l->n; i++) {
        for (int k = 0; k < 20; k++) fprintf(f, "%02x", l->f[i].sha[k]);
        fprintf(f, " %llu %llu %s\n", (unsigned long long)l->f[i].size, (unsigned long long)l->f[i].time, l->f[i].name);
    }
    bool ok = fputs("end names\n", f) >= 0 && !ferror(f);
    ok = !fclose(f) && ok;
    if (ok && unlink(path) && errno != ENOENT) ok = false; // the card's file system doesn't rename over a file
    return ok && !rename(t, path);
}
