// Reads the linked image (`bg3-link` makes it) and gives the engine (rt/) what it needs from C.
#include "profile.h"
#include "bg3_cpu.h"
#include "../../platform/os/linux_api.h"
#include "../../platform/os/os.h"
#include "lua_lazy.h"
#include "server_tick.h"
#include "people_distance.h"
#include "people_rate.h"
#include "shadow_parts.h"
#include "quick_boxes.h"
#include "quick_spheres.h"
#include "speakers.h"
#include "quick_ranges.h"
#include "quick_words.h"
#include "quick_cells.h"
#include "quick_names.h"
#include "game_leaks.h"
#include "keep_icons.h"
#include "systems.h"
#include "tree_rate.h"
#include "even_time.h"
#include "cloth_beside.h"
#include "render_size.h"
#include "sun_reach.h"
#include "timeline_scene.h"
#include "conversation.h"
#include "joints.h"
#include "tile_steps.h"
#include "physics_step.h"
#include "cloth_steps.h"
#include "uploads_along.h"
#include "ui_loop.h"
#include "system_rate.h"
#include "fetch_ahead.h"
#include "save_picture.h"
#include "cloth_mesh.h"
#include "quick_loads.h"
#include "turns.h"
#include "overlap.h"
#include "move_code.h"
#include "tweaks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOG(...) do { fprintf(stderr, "[code] " __VA_ARGS__); fputc('\n', stderr); } while (0)

char g_bg3_nxi_path[512];

void *bg3_rt_alloc(size_t size, size_t align) { return align <= 16 ? malloc(size) : aligned_alloc(align, (size + align - 1) & ~(align - 1)); }
void bg3_rt_free(void *p) { free(p); }
void bg3_rt_log(const char *text, size_t len) { LOG("%.*s", (int)len, text); }
void bg3_rt_abort(void) { fflush(stderr); abort(); }
void *bg3_rt_x87(void) {
    static __thread _Alignas(16) uint8_t state[256];
    return state;
}

int32_t bg3_rt_load(const uint8_t *meta, size_t meta_len, uint8_t *code, uint64_t exec, uint64_t main_span, uint64_t moved);

void w64_jit_set_aot_bundle(const uint8_t *p, size_t n) { (void)p, (void)n; }

static int read_all(int fd, uint8_t *to, size_t n, int64_t at) {
    while (n) {
        ssize_t r = lx_pread(fd, to, n < (8u << 20) ? n : 8u << 20, at);
        if (r <= 0) return -1;
        to += r, at += r, n -= (size_t)r;
    }
    return 0;
}

// Returns the number of functions, or a negative number.
int32_t w64_jit_open_cache(const char *unused) {
    (void)unused;
    struct { char magic[8]; uint32_t version, code_version, helpers, fns, relocs, imports; uint64_t code_offset, code_size, main_span, pads; } h; // nxi.rs: Header
    uint64_t t0 = os_monotonic_ns();
    int fd = lx_open(g_bg3_nxi_path, 0, 0);
    if (fd < 0 || read_all(fd, (uint8_t *)&h, sizeof h, 0) || memcmp(h.magic, "BG3NXI\0", 8)) {
        LOG("%s is missing or isn't a linked image", g_bg3_nxi_path);
        if (fd >= 0) lx_close(fd);
        return -1;
    }
    OsCode code;
    int32_t n = -1;
    uint8_t *meta = malloc(h.code_offset);
    if (!meta || os_code_alloc(&code, h.code_size)) LOG("no memory for %llu MiB of code", (unsigned long long)h.code_size >> 20);
    else if (read_all(fd, meta, h.code_offset, 0) || read_all(fd, code.rw, h.code_size, (int64_t)h.code_offset)) LOG("%s is cut short", g_bg3_nxi_path);
    else {
        bg3_tweak_code(meta, h.fns, code.rw, h.code_size);
        if (g_bg3_moved) {
            MoveImage image[4];
            int images = 0;
            for (const Bg3ElfImage *g; images < 4 && (g = bg3_elf_get_image(images)); images++) image[images] = (MoveImage){g->base - g_bg3_moved, g->map_size};
            uint64_t t1 = os_monotonic_ns();
            MoveCount c = bg3_move_code(meta + sizeof h, h.fns, code.rw, h.code_size, image, images, g_bg3_moved);
            LOG("moved %u + %u + %u addresses in the code, left %u numbers alone, %u unclear, %llu ms", c.literals, c.pairs, c.others, c.left, c.lost, (unsigned long long)(os_monotonic_ns() - t1) / 1000000);
        }
        bg3_lua_lazy_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_server_tick_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_people_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_people_rate_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_shadow_parts_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_quick_boxes_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_quick_spheres_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_speakers_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_quick_ranges_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_quick_words_code(meta, h.fns, code.rw, h.code_size);
        bg3_quick_cells_code(meta, h.fns, code.rw, h.code_size);
        bg3_quick_names_code(meta, h.fns, code.rw, h.code_size);
        bg3_keep_icons_code(meta, h.fns, code.rw, h.code_size);
        bg3_game_leaks_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_tree_rate_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_even_time_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_cloth_beside_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec, g_bg3_moved);
        bg3_render_size_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec, g_bg3_moved);
        bg3_sun_reach_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_tile_steps_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_joints_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_physics_step_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_cloth_steps_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_uploads_along_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_ui_loop_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_timeline_scene_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_conversation_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec, g_bg3_moved);
        bg3_system_rate_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec, g_bg3_moved);
        bg3_fetch_ahead_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_save_picture_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_cloth_mesh_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_turns_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_overlap_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        bg3_systems_code(meta, h.fns, code.rw, h.code_size, (uint64_t)(uintptr_t)code.exec);
        n = bg3_rt_load(meta, h.code_offset, code.rw, code.exec, bg3_elf_get_image(0)->map_size, g_bg3_moved);
        if (n >= 0) bg3_quick_loads_code(meta, h.fns, code.rw, h.code_size);
        bg3_profile_code((uint64_t)code.exec, h.code_size);
        if (n < 0) LOG("the engine refused the image: %d (-2: made by another version, -3: for another version of the game)", n);
        else if (os_code_seal(&code)) {
            LOG("couldn't make the code executable");
            n = -1;
        } else LOG("%llu MiB of code at 0x%llx, ready in %llu ms", (unsigned long long)h.code_size >> 20,
                   (unsigned long long)code.exec, (unsigned long long)(os_monotonic_ns() - t0) / 1000000);
    }
    free(meta);
    lx_close(fd);
    return n;
}
