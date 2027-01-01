// Fog of war on the Purah Pad's map (map_fog.c, setting MAP_FOG).
#pragma once
#include <stdint.h>
#include "fog_mask.h"
#ifdef __cplusplus
extern "C" {
#endif

void map_fog_poll(void);   // input thread, each pad read: whether the map is open and where the player has been
int map_fog_live(void);    // the world map is open with the setting on: the renderer has something to shade

// The visited picture of all layers, when it changed since *changes (0 at first): copied to out, 1. Any thread.
int map_fog_picture(uint32_t *changes, uint8_t out[FOG_LAYERS][FOG_H][FOG_W]);

typedef struct {
    int layer;
    float scale;      // layout units (1920 x 1080 over the picture) per metre
    float cx, cz;     // the world point in the middle
    float strength;   // how dark ground never visited gets, 0..1
} MapFogView;
int map_fog_view(MapFogView *out);   // 0 while nothing is to be shaded

#ifdef __cplusplus
}
#endif
