// The mirrored world (TOTK_MIRROR_WORLD): the 3D picture is turned left to right before the HUD is drawn (vk_post.c),
// so texts stay readable, and the sticks, the mouse and the motion sensor are turned to match it while they steer
// something in that picture. In the game's menus nothing is turned. Off by default; changes at once.
#pragma once
#include <stdint.h>

#include "motion.h"

#ifdef __cplusplus
extern "C" {
#endif

int mirror_world_on(void);       // the setting; any thread, at each draw
int mirror_world_steers(void);   // and what the player holds moves something in the mirrored picture, not in a menu

// The pad as the game is to have it: both sticks left for right.
void mirror_world_pad(int32_t left[2], int32_t right[2]);
// The motion sensor's states as a controller held in the mirror would give them.
void mirror_world_motion(MotionState *s, int count);

#ifdef __cplusplus
}
#endif
