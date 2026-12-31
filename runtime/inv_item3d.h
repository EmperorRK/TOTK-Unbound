// The item in hand of our inventory screens as the game's own model, in the scene of the inventory's Link (inv_item3d.c).
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int inv_item3d_supported(void);
void inv_item3d_want(const char *actor);    // from the screen, every picture: the item in hand, "" none
float inv_item3d_shown(const char *actor);  // 1 once this actor's model is standing in the UI scene, 0 otherwise
int inv_item3d_failed(const char *actor);   // 1 if the game refused or has no model for this actor

// inv_cam.c's side: where the model stands in the inventory's scene and how large it is; 0 while there is none, else its actor.
uint64_t inv_item3d_place(double middle[3], double *radius);
extern const double INV_ITEM3D_AT[3];
int inv_model_box(uint64_t actor, float middle[3], float *radius);   // inv_cam.c: of a model, as it was made

struct Cpu;
void inv_item3d_step(struct Cpu *c);        // the game's main loop, between two frames (armor_sets.c)

#ifdef __cplusplus
}
#endif
