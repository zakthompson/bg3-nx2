// See first_settings.h. The game picks medium models and shadows for a graphics chip that it doesn't know.
#include "first_settings.h"
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

// For quality and distance 0 is high, 1 medium, 2 low.
static const struct { const char *name; int value; } setting[] = {
    {"AnimationLODDetail", 2}, {"CASEnabled", 0}, {"CloudsQuality", 2}, {"DOF", 1}, {"DetailDistance", 2},
    {"FogQuality", 2}, {"GraphicSettingsVersion", 5}, {"InstanceDistance", 2}, {"ModelDetail", 2},
    {"RefreshRateDenominator", 1}, {"RefreshRateNumerator", 60}, {"SSSS", 0}, {"ScreenHeight", 720}, {"ScreenWidth", 1280},
    {"ShadowQuality", 2}, {"TerrainTextureDetail", 2}, {"TextureDetail", 2}, {"TextureFiltering", 3}, {"TripleBuffering", 0},
};

void bg3_first_settings(const char *user) {
    char path[1024];
    snprintf(path, sizeof path, "%s/Larian Studios", user);
    mkdir(user, 0777), mkdir(path, 0777);
    snprintf(path, sizeof path, "%s/Larian Studios/Baldur's Gate 3", user);
    mkdir(path, 0777);
    snprintf(path, sizeof path, "%s/Larian Studios/Baldur's Gate 3/graphicSettings.lsx", user);
    if (!access(path, F_OK)) return;
    FILE *f = fopen(path, "w");
    if (!f) return;
    fputs("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<save>\n"
          "    <version major=\"4\" minor=\"8\" revision=\"0\" build=\"700\"/>\n"
          "    <region id=\"Config\">\n        <node id=\"root\">\n"
          "            <attribute id=\"Version64\" type=\"int64\" value=\"36169534507319298\"/>\n            <children>\n", f);
    for (size_t i = 0; i < sizeof setting / sizeof *setting; i++)
        fprintf(f, "                <node id=\"ConfigEntry\">\n"
                   "                    <attribute id=\"MapKey\" type=\"FixedString\" value=\"%s\"/>\n"
                   "                    <attribute id=\"Type\" type=\"int32\" value=\"0\"/>\n"
                   "                    <attribute id=\"Value\" type=\"int32\" value=\"%d\"/>\n"
                   "                </node>\n", setting[i].name, setting[i].value);
    fputs("            </children>\n        </node>\n    </region>\n</save>\n", f);
    fclose(f);
}
