// The game's own ambient occlusion (TOTK_GAME_AO, percent of it kept, 100 = as the game draws it). See vk_game_ao.c.
#pragma once
#include "vk.h"

struct VkFxDraw;

typedef struct VkExec VkExec;
typedef struct VkExecJob VkExecJob;

int  vk_game_ao_wanted(void);   // 1 when the setting is below 100
// The factor on the environment block's VK_C13_AO_COLOR for the lighting of this frame, 1 for the game's own
// (vk_skycolor.c makes the change)
float vk_game_ao_color_scale(void);
// The hook before the lighting composite (VK_JOB_GAME_AO): scale blue for environment draws
int  vk_game_ao_plan(const VkExec *ex, int pass, VkExecJob *j);
void vk_game_ao_exec(VkExec *ex, const VkExecJob *j);
int  vk_game_ao_draw(VkExec *ex, struct VkFxDraw *d);
int  vk_game_ao_view(VkImageView *view, VkImage *image);
void vk_game_ao_release(void);
