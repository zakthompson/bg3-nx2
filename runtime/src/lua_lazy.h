#pragma once
#include <stdint.h>
// Lets the game's Lua scripts collect garbage only when there is some; see lua_lazy.c. BG3_LUA_LAZY=0 leaves it as it was.
// After bg3_move_code and before the code is sealed. `code` is where it can be written, `runs_at` where it will run.
int bg3_lua_lazy_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at);
// With every frame of the world: for comparing (BG3_AB=lua:…), and with BG3_LUA_LOG=1 the log gets how much memory they hold.
void bg3_lua_frame(void);
