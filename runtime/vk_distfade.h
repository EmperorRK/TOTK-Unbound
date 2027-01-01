// Smooth Distance Fade-In (runtime/vk_distfade.c, TOTK_DISTANCE_FADE).
// Runs in VK_JOB_SCENE_FX right after lighting composite: detects newly appearing distant scenery
// objects by comparing reprojected previous-frame linear depth and smoothly fades them in over ~1 s.
#pragma once

typedef struct VkExec VkExec;
typedef struct VkExecJob VkExecJob;

int vk_distfade_wanted(void);
void vk_distfade_exec(VkExec *ex, const VkExecJob *j);
void vk_distfade_release(void);
