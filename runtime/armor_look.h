// Armor look (runtime/armor_look.c, TOTK_ARMOR_LOOK): Link wears one piece and shows another. Defense, effects and the
// set bonus stay those of the piece he wears; the save and the inventory are not written.
#pragma once
#include <stdint.h>

#include "armor_sets.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ARMOR_LOOK_BARE "-"   // show nothing on that part

typedef struct {
    char actor[ARMOR_PARTS][ARMOR_ACTOR];   // "" the piece Link wears, ARMOR_LOOK_BARE nothing
    int dye[ARMOR_PARTS];                   // the game's dye number, -1 undyed
} ArmorLook;

// What the game itself dresses an empty part in
static inline const char *armor_bare_actor(int part) {
    return part == ARMOR_HEAD ? "Armor_999_Head" : part == ARMOR_UPPER ? "Armor_Default_Upper" : "Armor_Default_Lower";
}

int armor_look_available(void);   // this build and game version have the patch set
void armor_look_get(ArmorLook *out);
void armor_look_set(int part, const char *actor, int dye);   // kept in <profile>/armor-look.txt
int armor_look_wanted(void);      // the setting is on and a part has a look
int armor_look_command(const char *text);   // an input script's: look <part> <actor, - or worn> [dye], delete <actor>
int armor_look_held(void);        // Link still shows one: the per-frame step stays on until it is off

#ifdef __cplusplus
}
#endif

struct Cpu;
typedef struct {
    uint64_t equip, eu_reread;   // guest addresses
    uint64_t eu;                 // the EquipmentUser of the Link who is played, 0 without a loaded world
} ArmorLookGame;
void armor_look_step(struct Cpu *c, const ArmorLookGame *g);   // the main thread, between frames (armor_sets.c host_frame)
