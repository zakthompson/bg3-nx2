// The player's graphics settings: made once, added to once, and put back after a start with others.
#include "../platform/os/first_settings.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char user[] = "/tmp/bg3-settings-XXXXXX", path[256], text[65536];
static int value(const char *name) { // -1: not there; -2: there twice
    FILE *f = fopen(path, "r");
    assert(f);
    text[fread(text, 1, sizeof text - 1, f)] = 0;
    fclose(f);
    char key[128];
    snprintf(key, sizeof key, "value=\"%s\"/>", name);
    char *at = strstr(text, key);
    if (!at) return -1;
    if (strstr(at + 1, key)) return -2;
    return atoi(strstr(at, "id=\"Value\" type=\"int32\" value=\"") + 31);
}
static void edit(const char *from, const char *to) { // as the game or the player would
    value("");
    char *at = strstr(text, from);
    assert(at);
    FILE *f = fopen(path, "w");
    fprintf(f, "%.*s%s%s", (int)(at - text), text, to, at + strlen(from));
    fclose(f);
}
int main(void) {
    assert(mkdtemp(user));
    snprintf(path, sizeof path, "%s/Larian Studios/Baldur's Gate 3/graphicSettings.lsx", user);
    char version[256];
    snprintf(version, sizeof version, "%s/settings-version", user);

    bg3_first_settings(user); // none yet
    assert(value("ShadowQuality") == 2 && value("ScreenWidth") == 1280 && value("ResolutionUpscaleType") == 2);

    // The player turns upscaling off, which the game writes by leaving it out: it stays off.
    edit("value=\"ResolutionUpscaleType\"/>", "value=\"SomethingElse\"/>");
    bg3_first_settings(user);
    assert(value("ResolutionUpscaleType") == -1 && value("SomethingElse") == 2);

    // Settings from before there were versions get only the new ones.
    unlink(version);
    edit("value=\"ShadowQuality\"/>", "value=\"Mine\"/>");
    bg3_first_settings(user);
    assert(value("ResolutionUpscaleType") == 2 && value("FSR2Mode") == 2 && value("ShadowQuality") == -1 && value("Mine") == 2);

    // Others for one start, twice in a row, and then the player's own again.
    setenv("BG3_SETTINGS", "ResolutionUpscaleType=1 New=7", 1);
    bg3_first_settings(user);
    bg3_first_settings(user);
    assert(value("ResolutionUpscaleType") == 1 && value("New") == 7 && value("Mine") == 2);
    assert(strstr(text, "</children>\n        </node>\n    </region>\n</save>\n"));
    unsetenv("BG3_SETTINGS");
    bg3_first_settings(user);
    assert(value("ResolutionUpscaleType") == 2 && value("New") == -1 && value("Mine") == 2);
    setenv("BG3_UPSCALER", "2", 1);
    bg3_first_settings(user);
    assert(value("ResolutionUpscaleType") == 2 && value("FSR2Mode") == 0);
    unsetenv("BG3_UPSCALER");
    bg3_first_settings(user);
    assert(value("FSR2Mode") == 2);
    // What the player changes in the game during such a start stays, but not what that start itself had set.
    setenv("BG3_SETTINGS", "TextureDetail=3 New=7", 1), setenv("BG3_UPSCALER", "1", 1);
    bg3_first_settings(user);
    assert(value("TextureDetail") == 3 && value("ResolutionUpscaleType") == 1 && value("FSR1Mode") == 1 && value("New") == 7);
    edit("value=\"Mine\"/>", "value=\"Yours\"/>");
    edit("value=\"DOF\"/>", "value=\"NoDOF\"/>"); // the game leaves out what has its default
    unsetenv("BG3_UPSCALER");
    bg3_first_settings(user);
    assert(value("TextureDetail") == 3 && value("ResolutionUpscaleType") == 2 && value("FSR1Mode") == -1 && value("Yours") == 2 && value("DOF") == -1);
    unsetenv("BG3_SETTINGS");
    bg3_first_settings(user);
    assert(value("TextureDetail") == 2 && value("New") == -1 && value("Yours") == 2 && value("Mine") == -1 && value("DOF") == -1);
    assert(strstr(text, "</children>\n        </node>\n    </region>\n</save>\n"));
    char command[300];
    snprintf(command, sizeof command, "rm -r '%s'", user);
    assert(!system(command));
    printf("ok\n");
}
