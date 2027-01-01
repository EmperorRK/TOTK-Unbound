// Fog of war on the Purah Pad's map, the drawing (vk_map_fog.c). Its row of vk_fx_hooks (vk_pass.c).
#pragma once
#include "vk_pass.h"

int vk_map_fog_draw(VkExec *ex, VkFxDraw *d);
void vk_map_fog_pass_end(VkExec *ex);
void vk_map_fog_release(void);
