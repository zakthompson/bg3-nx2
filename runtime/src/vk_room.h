// What the graphics memory is used for; see vk_room.c.
#ifndef BG3_VK_ROOM_H
#define BG3_VK_ROOM_H
#include <vulkan/vulkan.h>
PFN_vkVoidFunction bg3_vk_room_function(const char *name, PFN_vkVoidFunction host); // `host`, or what notes the call and then makes it
void bg3_vk_room_device(VkDevice dev, PFN_vkGetDeviceProcAddr get);
void bg3_vk_room_frame(void);
void bg3_vk_room_print(void);
#endif
