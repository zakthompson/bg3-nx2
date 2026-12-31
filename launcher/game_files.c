// See game_files.h. Names and sizes of Steam's Linux files (depot 2378501, manifest 2237837045496325922; the program: depot 2330359, manifest 7214081855074270273), game version 4.1.1.7854485.
#include "game_files.h"
#include "big_file.h"
#include "language.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

const GameFile bg3_game_files[] = {
    {"bin/bg3", 224177416},
    {"bin/libOsiris.so", 1795520},
    {"bin/libBink2x64.so", 261432},
    {"Data/Assets.pak", 115417194},
    {"Data/DiceSet01.pak", 17969592},
    {"Data/DiceSet02.pak", 19348794},
    {"Data/DiceSet03.pak", 17514043},
    {"Data/DiceSet06.pak", 12982662},
    {"Data/Effects.pak", 438864541},
    {"Data/Engine.pak", 7039827},
    {"Data/EngineShaders.pak", 30332659},
    {"Data/Game.pak", 1116598983},
    {"Data/GamePlatform.pak", 81157},
    {"Data/Gustav_NavCloud.pak", 95851455},
    {"Data/Gustav_Textures.pak", 888878399},
    {"Data/Gustav_Video.pak", 1718353532},
    {"Data/Gustav.pak", 13186753328},
    {"Data/GustavX.pak", 185129297},
    {"Data/Icons.pak", 26884871},
    {"Data/Localization/English_Animations.pak", 3946081721},
    {"Data/Localization/English.pak", 14303901},
    {LANGUAGE_FILE, 573}, // in English; it may name another language
    {"Data/Localization/Voice.pak", 14997414385},
    {"Data/Localization/VoiceMeta.pak", 47948463},
    {"Data/LowTex.pak", 34457940},
    {"Data/Materials.pak", 364770186},
    {"Data/Models.pak", 8929633868},
    {"Data/Patch8_HotFix10.pak", 131714609},
    {"Data/Patch8_HotFix11.pak", 131468170},
    {"Data/Patch8_HotFix9.pak", 136753912},
    {"Data/PhysXOverlay.pak", 149670262},
    {"Data/PsoCache.pak", 258656},
    {"Data/Shared.pak", 162779988},
    {"Data/SharedSoundBanks.pak", 43505432},
    {"Data/SharedSounds.pak", 10859554561},
    {"Data/Textures_1.pak", 4294805696},
    {"Data/Textures_2.pak", 4280176384},
    {"Data/Textures_3.pak", 27356224},
    {"Data/Textures.pak", 4293034456},
    {"Data/VirtualTextures_1.pak", 4292870144},
    {"Data/VirtualTextures_10.pak", 4288675840},
    {"Data/VirtualTextures_11.pak", 4292870144},
    {"Data/VirtualTextures_12.pak", 4292870144},
    {"Data/VirtualTextures_13.pak", 4291821568},
    {"Data/VirtualTextures_14.pak", 4291821568},
    {"Data/VirtualTextures_15.pak", 4293918720},
    {"Data/VirtualTextures_16.pak", 4268752896},
    {"Data/VirtualTextures_17.pak", 4292870144},
    {"Data/VirtualTextures_18.pak", 4283432960},
    {"Data/VirtualTextures_19.pak", 2894069760},
    {"Data/VirtualTextures_2.pak", 4287627264},
    {"Data/VirtualTextures_3.pak", 4283432960},
    {"Data/VirtualTextures_4.pak", 4281335808},
    {"Data/VirtualTextures_5.pak", 4282384384},
    {"Data/VirtualTextures_6.pak", 4287627264},
    {"Data/VirtualTextures_7.pak", 4196401152},
    {"Data/VirtualTextures_8.pak", 4293918720},
    {"Data/VirtualTextures_9.pak", 4278190080},
    {"Data/VirtualTextures.pak", 4292500575},
};
const int bg3_game_file_count = sizeof bg3_game_files / sizeof *bg3_game_files;

int game_look(const char *game, GameLook *l) {
    memset(l, 0, sizeof *l);
    l->language = language_now(game);
    l->no_language = l->language > 0 && !language_there(game, l->language);
    for (int i = 0; i < bg3_game_file_count; i++) {
        const GameFile *f = &bg3_game_files[i];
        char path[600];
        struct stat st;
        int there = snprintf(path, sizeof path, "%s/%s", game, f->path) < (int)sizeof path && !stat(path, &st);
        if (there && S_ISDIR(st.st_mode) && f->size >> 32 && big_file_join(path, f->size)) l->joined++, there = !stat(path, &st);
        there = there && S_ISREG(st.st_mode);
        const int named = !strcmp(f->path, LANGUAGE_FILE); // its size depends on the name in it
        if (there && (named ? l->language >= 0 : (uint64_t)st.st_size == f->size)) { l->there++; continue; }
        if (there) l->wrong++;
        else l->missing++;
        if (!i && there && st.st_size > 100000000) l->other_version = 1;
        l->too_large += f->size >> 32 != 0;
        l->bytes += f->size;
        if (!l->first) l->first = f->path;
    }
    return !l->missing && !l->wrong && !l->no_language;
}
