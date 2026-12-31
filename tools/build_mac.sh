#!/bin/bash
# Builds the Mac test harness: platform/mac/main.c with the runtime and the engine. Prints the program's path.
# Vulkan's headers and MoltenVK come from $BG3_MOLTENVK_DIR; see docs/building.md.
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
source tools/caps.sh
out="$BG3NX_FAST/build/mac"
mkdir -p "$out"
tools/build_rt.sh aarch64-apple-darwin >&2
sources=(platform/mac/{main,os_mac,files_mac,touch,watch,vulkan_mac,devices_mac}.c platform/os/{sync,pieces,fds,linux_misc,missing,stdio,archive_cache,first_settings,temp_saves,events,pad,place,save_sender}.c launcher/steam_{wire,net,login,cloud,sync,run}.c
  runtime/src/{elf_loader,alpha_cut,game_leaks,story,hide_ui,keep_icons,tile_steps,pass_time,bind_stages,upscale,lock_try,speakers,sysv_dispatch,threads,profile,save_picture,lua_lazy,game_set,server_tick,people_distance,people_rate,physics_step,cloth_steps,uploads_along,shadow_parts,quick_boxes,quick_spheres,even_time,cloth_beside,render_size,chip_time,visible,unseen,unseen_box,quick_ranges,sun_reach,ui_loop,timeline_scene,conversation,system_rate,prefer,fetch_ahead,cloth_mesh,quick_loads,tree_rate,turns,overlap,systems,hold_first,waits,unwind,nxi_load,translate,move_code,tweaks,spv_index,index_order,order_cache,shadow_model,vk_index,libc_shim,libc_nx2,stubs_shim,vk_bridge,vk_shot,vk_fps,vk_buffer,vk_queue,vk_far_shadow,vk_effects,corners,joints,vk_fsr,depth_pass,vk_slow,vk_room,vk_slim,vk_ab,vk_wait,vk_one_queue,vk_cache,shaders_once,load_state,quick_words,quick_cells,quick_names,vk_trace,alsa_bridge,pulse_bridge,sdl2_bridge}.c)
objects=()
made="$(tools/build_upscalers.sh mac)" # so that this ends here if they fail
{ read -ra defines || true; read -r upscalers || true; } <<<"$made"
for s in "${sources[@]}"; do
  o="$out/$(basename "$s" .c).o"
  objects+=("$o")
  # Rebuild when the source or any header is newer.
  if [[ ! -e $o || $s -nt $o || -n $(find runtime/include platform/os runtime/src launcher -name '*.h' -newer "$o" | head -1) ]]; then
    clang -std=gnu11 -O2 -g -Wall ${defines[@]+"${defines[@]}"} -Iruntime/include -Iplatform/os/include -I"$BG3_MOLTENVK_DIR/include" -c "$s" -o "$o"
  fi
done
clang -g "${objects[@]}" "$BG3NX_FAST/build/rt/aarch64-apple-darwin/release/libbg3rt.a" ${upscalers:+"$upscalers"} -lcurl -lz -lc++ -o "$out/bg3-mac"
echo "$out/bg3-mac"
