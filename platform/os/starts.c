// See starts.h.
#include "starts.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *trim(char *s) {
    s += strspn(s, " \t");
    size_t n = strlen(s);
    while (n && strchr(" \t\r\n", s[n - 1])) s[--n] = 0;
    return s;
}
int starts_read(const char *path, Start *out) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[sizeof out->title + sizeof out->settings];
    int n = 0;
    while (n < STARTS_MAX && fgets(line, sizeof line, f)) {
        char *settings = strchr(line, '|');
        if (settings) *settings++ = 0;
        const char *title = trim(line);
        if (!*title || *title == '#') continue;
        snprintf(out[n].title, sizeof out[n].title, "%s", title);
        snprintf(out[n].settings, sizeof out[n].settings, "%s", settings ? trim(settings) : "");
        n++;
    }
    fclose(f);
    return n;
}
void starts_use(const Start *s) {
    char all[sizeof s->settings], *rest = NULL;
    snprintf(all, sizeof all, "%s", s->settings);
    for (char *one = strtok_r(all, "|", &rest); one; one = strtok_r(NULL, "|", &rest)) {
        char *name = trim(one), *value = strchr(name, '=');
        if (!value || value == name) continue;
        *value++ = 0;
        setenv(name, value, 1);
        fprintf(stderr, "[main] setting %s=%s\n", name, value);
    }
}
