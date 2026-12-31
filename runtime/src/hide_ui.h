// The interface left out of the picture, for pictures and films (hide_ui.c).
#pragma once
#include <vulkan/vulkan.h>
int bg3_hide_ui_wanted(void);                                                       // BG3_HIDE_UI=1
int bg3_hide_ui_pressed(void);                                                      // the right stick was pressed: 1 if that is for this and not for the game
void bg3_hide_ui_pipeline(VkPipeline p, const VkGraphicsPipelineCreateInfo *of);     // a new one
int bg3_hide_ui_draws(VkPipeline p);                                                // 1 if it draws the interface
int bg3_hide_ui_now(void);                                                          // 1 while it is hidden
