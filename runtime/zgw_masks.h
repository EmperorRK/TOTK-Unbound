// zgw_masks.c: ZGW's headgear without its masks, each a patch of the Mods tab (mods.h MOD_PATCH_MASKS).
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    const char *id, *name;         // in mod_patches_on, and the headgear's name in ZGW
    const char *models[2];         // Model/<...>.bfres.mc in the mod; the second is the cut for a collar, or NULL
    const char *parts[3];          // the shapes that make up the mask, by the name before "__"; NULL after the last
} ZgwMask;

enum { ZGW_MASKS = 15 };
extern const ZgwMask zgw_masks[ZGW_MASKS];

// Takes a mask out of an unpacked model, in place. How many shapes are gone; 0 when the model is not as expected or has
// none of them, and then nothing is changed.
int zgw_mask_strip(uint8_t *raw, size_t n, const ZgwMask *mask);

// The same for a packed one (.bfres.mc). *out is malloc'd when the result is not 0.
int zgw_mask_model(const void *in, size_t n, const ZgwMask *mask, void **out, size_t *out_n);
