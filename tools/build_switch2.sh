#!/bin/bash
# Builds the console program from the runtime, the engine and platform/switch2. Prints the .nro's path.
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
source "$DEVKITPRO/switch2vars.sh"
out="$BG3NX_FAST/build/switch2"
mkdir -p "$out"
tools/build_rt.sh aarch64-unknown-none >&2
sources=(platform/switch2/{main,os_switch2,files_switch2,vulkan_switch2,devices_switch2,monitor,page_test,card_test,card_device,spread,log,gpu_cache,driver_times,big_malloc,quick_lock,report_text,error_reports}.c platform/os/{sync,pieces,fds,linux_misc,missing,stdio,archive_cache,small_textures,first_settings,temp_saves,card_names,starts,log_folder,events,pad,pages,blocks,place,save_sender}.c launcher/steam_{wire,net,login,cloud,sync,run}.c
  runtime/src/{elf_loader,alpha_cut,game_leaks,story,hide_ui,keep_icons,tile_steps,pass_time,bind_stages,upscale,lock_try,speakers,sysv_dispatch,threads,profile,save_picture,lua_lazy,game_set,server_tick,people_distance,people_rate,physics_step,cloth_steps,uploads_along,shadow_parts,quick_boxes,quick_spheres,even_time,cloth_beside,render_size,chip_time,visible,unseen,unseen_box,quick_ranges,sun_reach,ui_loop,timeline_scene,conversation,system_rate,prefer,fetch_ahead,cloth_mesh,quick_loads,tree_rate,turns,overlap,systems,hold_first,waits,unwind,nxi_load,translate,move_code,tweaks,spv_index,index_order,order_cache,shadow_model,vk_index,libc_shim,libc_nx2,stubs_shim,alsa_bridge,pulse_bridge,sdl2_bridge,vk_bridge,vk_shot,vk_fps,vk_buffer,vk_queue,vk_far_shadow,vk_effects,corners,joints,vk_fsr,depth_pass,vk_slow,vk_room,vk_slim,vk_ab,vk_wait,vk_one_queue,vk_cache,shaders_once,load_state,quick_words,quick_cells,quick_names,vk_trace}.c)
objects=()
made="$(tools/build_upscalers.sh switch2)" # so that this ends here if they fail
{ read -r UPSCALER_DEFINES || true; read -r upscalers || true; } <<<"$made"
export UPSCALER_DEFINES
todo=()
# The log names the commit it was built from
build="$(git rev-parse --short HEAD 2>/dev/null || echo unknown)"; git diff --quiet HEAD 2>/dev/null || build+="+"
[[ $build == "$(cat "$out/build.txt" 2>/dev/null)" ]] || { rm -f "$out/main.o"; echo "$build" > "$out/build.txt"; }
export BG3_BUILD="$build"
# Reading this clock ends the program on the console (logs 175, 176), but not on the Mac
if grep -n 'mrs.*cntvct_el0' "${sources[@]}" runtime/src/*.h platform/os/*.h; then echo "use os_monotonic_ns() or armGetSystemTick()" >&2; exit 1; fi
for s in "${sources[@]}"; do
  o="$out/$(basename "$s" .c).o"
  objects+=("$o")
  if [[ ! -e $o || $s -nt $o || -n $(find runtime/include platform/os platform/switch2 runtime/src launcher -name '*.h' -newer "$o" | head -1) ]]; then todo+=("$s"); fi
done
if (( ${#todo[@]} )); then
  printf '%s\n' "${todo[@]}" | xargs -P "$BG3NX_JOBS" -I{} sh -c \
    'aarch64-none-elf-gcc -std=gnu11 $ARCH -O2 -g -Wall -DBG3_BIG_MALLOC "-DBG3_BUILD=\"$BG3_BUILD\"" $UPSCALER_DEFINES -ffunction-sections -fdata-sections $CPPFLAGS -I"$DEVKITPRO/portlibs/switch/include" -Iruntime/include -c "$1" -o "$2/$(basename "$1" .c).o"' _ {} "$out"
fi
# Rust's library brings plain versions of these, 8 bytes at a time, and maths functions, and would come first for the whole program
# and for the game. So the console's own go before it.
libc="$(aarch64-none-elf-gcc -specs="$DEVKITPRO/libounce/switch.specs" $ARCH $LDFLAGS -print-file-name=libc.a)"
mkdir -p "$out/libc" && (cd "$out/libc" && aarch64-none-elf-ar x "$libc" libc_a-{memcpy,memmove,memset,memcmp,strlen}.o)
aarch64-none-elf-gcc -specs="$DEVKITPRO/libounce/switch.specs" -g $ARCH -Wl,--gc-sections -Wl,--wrap=mutexLock,--wrap=gsvGpuMap,--wrap=gsvGpuRegisterMemory,--wrap=gsvGpuUnregisterMemory,--wrap=malloc,--wrap=calloc,--wrap=memalign,--wrap=aligned_alloc,--wrap=posix_memalign,--wrap=free,--wrap=realloc,--wrap=malloc_usable_size,--wrap=_malloc_r,--wrap=_calloc_r,--wrap=_memalign_r,--wrap=_realloc_r,--wrap=_free_r,--wrap=heapGetFreeSize -Wl,-Map,"$out/bg3-nx2.map" "${objects[@]}" \
  "$out"/libc/*.o -lm "$BG3NX_FAST/build/rt/aarch64-unknown-none/release/libbg3rt.a" ${upscalers:+"$upscalers"} $LDFLAGS -L"$DEVKITPRO/portlibs/switch/lib" -lcurl -lz -lvulkan -lkaihen -lnx -lstdc++ -lm -o "$out/bg3-nx2.elf"
[[ -n ${BG3NX_DRIVER_AS_IS:-} ]] || python3 tools/patch_driver.py "$out/bg3-nx2.elf" # its commands in cached memory
"$DEVKITPRO/tools/bin/nacptool" --create "Baldur's Gate 3 (NX2) game" "bg3-nx2" "$(sed -n 's/^#define BG3_VERSION "\(.*\)"/\1/p' platform/os/version.h)" "$out/bg3-nx2.nacp" >/dev/null
"$DEVKITPRO/tools/bin/elf2nro" "$out/bg3-nx2.elf" "$out/bg3-nx2.nro" --nacp="$out/bg3-nx2.nacp" --icon=launcher/icon.jpg >/dev/null
echo "$out/bg3-nx2.nro"
