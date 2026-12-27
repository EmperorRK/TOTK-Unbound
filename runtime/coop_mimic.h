// ZGW chest mimic animations (Enemy_ZGW_ChestMimic): synced across players by animation clip and frame, because a mimic stays
// closed in CloseWait until a player opens it in their own game. Any player whose local mimic leaves idle drives its animation
// and facing on the others' games (whether map-placed or spawned).
//   "i m <player> <key> <place> <x y z> <qx qy qz qw> <sk_clip> <sk_frame> <mt_clip> <mt_frame> <active>"
#pragma once
#include <stdint.h>

void coop_mimic_line(int player, uint64_t key, const char *rest);   // network thread: an "i m" line
void coop_mimic_tick(double now, int looked);                       // game thread, from coop_foes_tick
void coop_mimic_left(void);                                         // any thread: session ended
int coop_mimic_busy(uint64_t actor);                                // 1 while this mimic's animation/facing is driven here or remotely
void coop_mimic_list(uint64_t ctl);                                 // animation threads, from anim_player.c at_hand_over
