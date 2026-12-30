// See first_settings.h. The game picks medium models and shadows for a graphics chip that it doesn't know.
#include "first_settings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// 0 is high, 1 medium, 2 low; but for textures, fog and clouds 0 is ultra, 1 high, 2 medium, 3 low. Low fog and clouds gained
// nothing on the Nautiloid. `since` is the version of this list that a setting came with.
// The game leaves out of its file what has its own default, so a missing setting can also be the player's choice.
#define VERSION 2
static const struct { const char *name; int value, since; } setting[] = {
    {"AnimationLODDetail", 2, 1}, {"CASEnabled", 0, 1}, {"CloudsQuality", 2, 1}, {"DOF", 1, 1}, {"DetailDistance", 2, 1},
    {"FogQuality", 2, 1}, {"GraphicSettingsVersion", 5, 1}, {"InstanceDistance", 2, 1}, {"ModelDetail", 2, 1},
    {"RefreshRateDenominator", 1, 1}, {"RefreshRateNumerator", 60, 1}, {"SSSS", 0, 1}, {"ScreenHeight", 720, 1}, {"ScreenWidth", 1280, 1},
    {"ShadowQuality", 2, 1}, {"TerrainTextureDetail", 2, 1}, {"TextureDetail", 2, 1}, {"TextureFiltering", 3, 1}, {"TripleBuffering", 0, 1},
    // Type 1 is FSR 1, 2 is FSR 2. FSR2Mode 0 draws 1/1.5 of the width, 1 1/1.7, 2 half; FSR1Mode 0 to 3 1/1.3, 1/1.5, 1/1.7, half.
    {"ResolutionUpscaleType", 2, 2}, {"FSR2Mode", 2, 2},
};
static const char empty[] = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<save>\n"
                            "    <version major=\"4\" minor=\"8\" revision=\"0\" build=\"700\"/>\n"
                            "    <region id=\"Config\">\n        <node id=\"root\">\n"
                            "            <attribute id=\"Version64\" type=\"int64\" value=\"36169534507319298\"/>\n            <children>\n"
                            "            </children>\n        </node>\n    </region>\n</save>\n";
enum { SIZE = 64 << 10 };

enum { NONE = -1 };
static int get(const char *text, const char *name) { // NONE: not there
    char key[160];
    snprintf(key, sizeof key, "id=\"MapKey\" type=\"FixedString\" value=\"%s\"/>", name);
    const char *at = strstr(text, key), *end = at ? strstr(at, "</node>") : NULL, *value = at ? strstr(at, "id=\"Value\" type=\"int32\" value=\"") : NULL;
    return value && end && value < end ? atoi(value + strlen("id=\"Value\" type=\"int32\" value=\"")) : NONE;
}
// Changes or adds one setting in the text of the file, or takes it out (NONE). 0 if it isn't such a file or has no room.
static int set(char *text, const char *name, int value) {
    char key[160], entry[512];
    snprintf(key, sizeof key, "id=\"MapKey\" type=\"FixedString\" value=\"%s\"/>", name);
    char *old = strstr(text, key);
    if (old) { // out with the old one, from its <node to its </node>
        char *end = strstr(old, "</node>\n");
        while (old > text && strncmp(old, "<node", 5)) old--;
        while (old > text && old[-1] != '\n') old--;
        if (!end || old == text) return 0;
        end += strlen("</node>\n");
        memmove(old, end, strlen(end) + 1);
    }
    if (value == NONE) return 1;
    char *at = strstr(text, "            </children>\n        </node>\n    </region>");
    int n = snprintf(entry, sizeof entry,
                     "                <node id=\"ConfigEntry\">\n"
                     "                    <attribute id=\"MapKey\" type=\"FixedString\" value=\"%s\"/>\n"
                     "                    <attribute id=\"Type\" type=\"int32\" value=\"0\"/>\n"
                     "                    <attribute id=\"Value\" type=\"int32\" value=\"%d\"/>\n"
                     "                </node>\n", name, value);
    if (!at || n >= (int)sizeof entry || strlen(text) + (size_t)n >= SIZE) return 0;
    memmove(at + n, at, strlen(at) + 1);
    memcpy(at, entry, (size_t)n);
    return 1;
}
static int read_all(const char *path, char *to) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    size_t n = fread(to, 1, SIZE - 1, f);
    int whole = feof(f) && !ferror(f);
    fclose(f);
    to[n] = 0;
    return whole;
}
// Through a second file, so that a start cut short leaves the old one.
static int write_all(const char *path, const char *text) {
    char part[1060];
    snprintf(part, sizeof part, "%s.part", path);
    FILE *f = fopen(part, "w");
    if (!f) return 0;
    int ok = fputs(text, f) >= 0;
    ok = !fclose(f) && ok;
    if (!ok) return unlink(part), 0;
    unlink(path); // the console's rename doesn't replace
    return !rename(part, path);
}

void bg3_first_settings(const char *user) {
    char folder[900], path[1024], own[1040], versions[1024], number[16], once_names[1040];
    snprintf(folder, sizeof folder, "%s/Larian Studios", user);
    mkdir(user, 0777), mkdir(folder, 0777);
    snprintf(folder, sizeof folder, "%s/Larian Studios/Baldur's Gate 3", user);
    mkdir(folder, 0777);
    snprintf(path, sizeof path, "%s/graphicSettings.lsx", folder);
    snprintf(own, sizeof own, "%s.own", path);
    snprintf(once_names, sizeof once_names, "%s.once", path);
    snprintf(versions, sizeof versions, "%s/settings-version", user);
    char *text = malloc(SIZE);
    if (!text) return;
    // The last start had settings of its own (`once` has which). Those go back to what the player had; what else they have changed in the game stays.
    char *before = malloc(SIZE), *names = malloc(SIZE);
    if (before && names && read_all(own, before)) {
        if (read_all(once_names, names) && read_all(path, text)) {
            char name[64];
            int value, used, good = 1;
            for (const char *s = names; sscanf(s, " %63[A-Za-z0-9]=%d%n", name, &value, &used) == 2; s += used) good &= set(text, name, get(before, name));
            if (!good) strcpy(text, before);
        } else strcpy(text, before);
        if (write_all(path, text)) unlink(own), unlink(once_names);
    }
    free(before), free(names);

    int known = 0;
    if (read_all(versions, text)) known = atoi(text);
    if (access(path, F_OK)) known = 0, strcpy(text, empty);
    else if (!read_all(path, text)) goto out;
    else if (!known) known = 1; // from before there was a version
    int changed = 0;
    for (size_t i = 0; i < sizeof setting / sizeof *setting; i++)
        if (setting[i].since > known) changed |= set(text, setting[i].name, setting[i].value);
    if (changed && !write_all(path, text)) goto out;
    snprintf(number, sizeof number, "%d\n", VERSION);
    if (known < VERSION) write_all(versions, number);

    const char *once = getenv("BG3_SETTINGS"), *upscaler = getenv("BG3_UPSCALER");
    char all[1024];
    // FSR1Mode 1 and FSR2Mode 0 are 853x480; from there on render_size.c chooses, once the world is played.
    const char *type = !upscaler ? "" : !strcmp(upscaler, "1") ? "ResolutionUpscaleType=1 FSR1Mode=1" : !strcmp(upscaler, "2") ? "ResolutionUpscaleType=2 FSR2Mode=0" : "";
    if (snprintf(all, sizeof all, "%s %s", once ? once : "", type) >= (int)sizeof all) fprintf(stderr, "[settings] BG3_SETTINGS is too long\n");
    else if (all[strspn(all, " ")] && write_all(once_names, all) && write_all(own, text)) {
        char name[64];
        int value, used;
        for (const char *s = all; sscanf(s, " %63[A-Za-z0-9]=%d%n", name, &value, &used) == 2; s += used)
            fprintf(stderr, "[settings] %s=%d for this start%s\n", name, value, set(text, name, value) ? "" : ": failed");
        write_all(path, text);
    }
out:
    free(text);
}
