// Fireworks: what a placed emitter of the kind "fireworks" sends up (vk_emitters.c). See fireworks.c.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FW_RISE 1.5f        // s from the launch to the burst; shaders/particles_vs.vert has the same number
#define FW_FAR 1500.0f      // m from the camera at which a spot stops showing
enum { FW_SHELLS = 128, FW_SPARKS = 491, FW_LIGHTS = 6 };   // FW_SPARKS: the quads of one shell, as the shader numbers them
enum { FW_PEONY, FW_RING, FW_WILLOW, FW_CRACKLE, FW_TRIFORCE, FW_TYPES };

typedef struct {
    float burst[3];         // world, where it opens
    float lean[2];          // m east and south the shell drifts while it rises
    float age, radius;      // s since the launch; m
    float rgb[3];           // linear
    int type;               // FW_*
    uint32_t seed;
} FwShell;
typedef struct { float pos[3], rgb[3], reach; } FwLight;   // world; the light in wlight.comp's units; m

// The replay's thread, once a frame as it plans (vk_particles.c): moves the shows on by dt and lists the shells in the
// air. right is the camera's right in the world, for the side a bang comes from.
int  fireworks_step(double dt, const float cam[3], const float right[3], FwShell out[FW_SHELLS]);
float fireworks_height(float radius);                 // m from the ground to the burst
double fireworks_clock(void);                         // any thread: s of show so far, as the shells count it
int  fireworks_on(void);                              // any thread: 1 while a show is near enough to be stepped
int  fireworks_lights(FwLight out[FW_LIGHTS]);        // any thread: the bursts that light the ground now
void fireworks_mix(float *const *rows, int channels, int frames, int rate, float gain);   // the sound renderer's thread

#ifdef __cplusplus
}
#endif
