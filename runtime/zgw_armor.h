// ZGW armor patches applied to the mod's actor packs at start (rom_made.c).
#pragma once
#include <stddef.h>
#include <stdint.h>

// Returns a malloc'd copy of the little-endian BYML ArmorParam with `{ArmorEffectType: effect}` added to its
// ArmorEffect array, or NULL if it already has that effect or the table is not of the expected form.
uint8_t *zgw_armor_add_effect(const uint8_t *in, size_t n, const char *effect, size_t *out_n);

// Adds ClimbWaterfall to Armor_ZoraSwimsuit_Upper's ArmorParam inside a Zora Royal Sash actor pack (.pack.zs).
// Returns 1 with a malloc'd pack in *out, or 0 if nothing changed or the pack could not be rewritten.
int zgw_zora_waterfall_pack(const void *in, size_t n, const void *zsdic, size_t zsdic_n, void **out, size_t *out_n);
