// What is fused to Link's weapon or shield, not drawn (fuse_hide.c).
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

int fuse_hide_wanted(void);   // a switch is on
int fuse_hide_held(void);     // something is hidden: the step has to run until it is shown again
struct Cpu;
void fuse_hide_step(struct Cpu *c);    // once a frame, between frames on the game's main thread

#ifdef __cplusplus
}
#endif
