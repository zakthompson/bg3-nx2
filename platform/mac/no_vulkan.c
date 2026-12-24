// Stands in for vk_bridge.c: the game finds no Vulkan.
#include "bg3_cpu.h"
uint64_t g_bg3_yield_cnt, g_bg3_futex_cnt, g_bg3_present_sleep_ns;
int g_bg3_present_tid;
void bg3_register_vk_shims(void) {}
void *bg3_vk_dlopen(void) { return NULL; }
uint64_t bg3_vk_dlsym(const char *name) { (void)name; return 0; }
