#!/usr/bin/env bash
# Tests platform/os on this Mac.
set -euo pipefail
cd "$(dirname "$0")/.."
. tools/env.sh
out="$BG3NX_FAST/build/tests"
mkdir -p "$out"
# What every test is linked with, compiled once
rm -rf "$out/shared"
mkdir -p "$out/shared"
shared=() tests=()
for f in platform/os/{sync,pieces,fds,linux_misc,missing,stdio,pages,blocks,place,archive_cache,small_textures,events,first_settings,starts}.c platform/mac/{os_mac,files_mac,touch,watch_off}.c; do
  o="$out/shared/$(basename "$f" .c).o"
  clang -std=gnu11 -O2 -g -Wall -Wextra -Itests/console_stand_ins -isystem "$BG3_MOLTENVK_DIR/include" -c "$f" -o "$o" &
  tests+=($!) shared+=("$o")
done
for t in "${tests[@]}"; do wait "$t"; done
run() {
  clang -std=gnu11 -O2 -g -Wall -Wextra -Itests/console_stand_ins -isystem "$BG3_MOLTENVK_DIR/include" "tests/$1.c" "${shared[@]}" -lz -o "$out/$1"
  result=$("$out/$1" | tail -1) || { echo "$1: failed: $result"; return 1; }
  echo "$1: $result"
}
# Against the console's own allocator, if its library is here.
console_heap() {
  local lib="${DEVKITPRO:-/opt/devkitpro}/libounce/lib/libounce.a" gnu="${DEVKITPRO:-/opt/devkitpro}/devkitA64/bin/aarch64-none-elf" dir="$out/console_heap"
  [[ -e $lib ]] || { echo "console_heap_test: skipped: no libounce"; return; }
  mkdir -p "$dir"
  (cd "$dir" && "$gnu-ar" x "$lib" malloc.o heap_pages.o)
  "$gnu-gcc" -O2 -ffreestanding -fno-builtin -march=armv8.2-a -mtp=soft -c tests/console_heap/stand_ins.c -o "$dir/stand_ins.o"
  "$gnu-ld" -T tests/console_heap/link.ld "$dir"/{stand_ins,malloc,heap_pages}.o -o "$dir/heap.elf"
  "$gnu-objcopy" -O binary "$dir/heap.elf" "$dir/heap.bin"
  clang -std=gnu11 -O2 -g -Wall -Wextra tests/console_heap_test.c -o "$out/console_heap_test"
  # The console's code uses x18, which macOS clears when it switches threads. So a crash (139) may mean nothing: once more. With much else running it is every other time.
  local code try what
  for what in "" act3; do
    for try in {1..20}; do
      code=0
      result=$("$out/console_heap_test" "$dir/heap.bin" $what | tail -1) || code=$?
      [[ $code == 139 ]] || break
    done
    [[ $code == 0 ]] || { echo "console_heap_test $what: failed: $result"; return 1; }
    echo "console_heap_test $what: $result"
  done
}
spv_index() {
  result=$(tests/spv_index/run.sh "$out" | tail -1) || { echo "spv_index: failed: $result"; return 1; }
  echo "spv_index: $result"
}
console_heap &
tests=($!)
spv_index &
tests+=($!)
for t in sync_test linux_api_test pages_test blocks_test pieces_test archive_cache_test small_textures_test events_test first_settings_test temp_saves_test card_names_test log_folder_test starts_test steam_wire_test steam_login_test steam_cloud_test steam_sync_test steam_run_test steam_depot_test game_load_test log_test index_order_test order_cache_test shadow_model_test vk_queue_test vk_slim_test vk_one_queue_test vk_far_shadow_test vk_fsr_test upscale_test alpha_cut_test depth_pass_test vk_ab_test render_size_test visible_test unseen_test unseen_box_test place_test move_code_test lua_lazy_test game_set_test server_tick_test people_distance_test people_rate_test shadow_parts_test quick_boxes_test quick_spheres_test speakers_test sun_reach_test ui_loop_test physics_step_test cloth_steps_test uploads_along_test timeline_scene_test conversation_test shaders_once_test load_state_test quick_words_test quick_cells_test quick_names_test still_plants_test keep_icons_test game_leaks_test missing_test corners_test vk_effects_test chip_time_test joints_test system_rate_test prefer_test prefer_watch_test vk_buffer_test vk_ab_many_test even_time_test cloth_beside_test quick_ranges_test fetch_ahead_test bind_stages_test quick_lock_test cloth_mesh_test quick_loads_test save_picture_test tree_rate_test turns_test watch_test overlap_test systems_test hold_first_test page_time_test clock_plan_test report_text_test launcher_options_test game_files_test; do
  run $t &
  tests+=($!)
done
for t in "${tests[@]}"; do wait "$t"; done
run quick_bind_test # with every core, so by itself
run vk_wait_test # by itself, as it measures times
run profile_test # the same
run waits_test
