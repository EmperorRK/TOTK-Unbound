// Poses of the inventory's Link on the armour screen (runtime/inv_pose.c): the Purah Pad's selfie poses and, with ZGW, the
// poses of its wheel.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct Cpu;
int inv_pose_count(void);         // poses this game has, 0 until the armour screen was up once
int inv_pose_now(void);           // the chosen one from 1, 0: Link stands as the game has him
uint64_t inv_pose_chosen_ns(void);   // when it was chosen, 0 never
// The input poll's side: one on or back (by), or back to the game's own stance (by 0).
void inv_pose_choose(int by);
// Once per frame on the main thread between frames (armor_sets.c host_frame). Keeps the registers.
void inv_pose_frame(struct Cpu *c);

#ifdef __cplusplus
}
#endif
