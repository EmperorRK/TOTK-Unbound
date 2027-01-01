// What stands behind Link on our inventory screens: the player's picture (inv_bg) or the theme's color (inv_theme).
#pragma once
#include "vk_exec.h"
struct VkFxDraw;
int  vk_inv_bg_draw(VkExec *ex, struct VkFxDraw *d);   // draw hook (vk_pass.c): asks for the end of the inventory's tonemap pass
void vk_inv_bg_pass_end(VkExec *ex);
void vk_inv_bg_release(void);
