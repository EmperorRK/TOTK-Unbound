// People react to ZGW's Princess' New Clothes as if Link wore nothing. A patch listed under ZGW in the Mods tab
// (mods.h MOD_PATCH_NEW_CLOTHES), off by default, live.
//
// The set is made of armor pieces like any other (Armor_DefaultNude_Upper and _Lower, with a number after "Nude" for each
// upgrade), so the game sees Link as dressed. Two of its questions get another answer here (patch set new_clothes in
// recomp/patches-v121.txt and patches-v143.txt), nothing else about the pieces changes: defense, effects, set bonus,
// dyes and upgrades stay as they are, and so do the footsteps and the speeds the game gives a bare Link.
//
// - Looks. Each frame the player's update compares the names of what he wears with Armor_Default_Upper and
//   Armor_Default_Lower, the bare body, and marks him as the interest NakedPlayer when both match. People near him look,
//   step back or call out. worn_hook runs before each comparison, with the worn name and the bare one in registers, and
//   puts the bare one in place of a piece of the set. A bare half and a piece of the set count together.
// - Talk. A conversation asks whether the pieces he wears are of the series "Naked" (EventQueryPlayerEquipArmorSeries).
//   series_hook runs before the comparison of the two series names. The set's series is DefaultNude.
//
// The question whether a part is empty (EventQueryCheckPlayerState, main+0xa0dfd0 on 1.2.1) stays as it is: the dye shop
// asks it, and the set can be dyed.
#include <stdatomic.h>
#include <string.h>

#include "cpu.h"
#include "host.h"
#include "mods.h"
#include "zgw_clothes.h"

#define SET_PREFIX "Armor_DefaultNude"
enum { ACTOR_NAME = 0x18 };   // in an actor: a pointer to its name

static const char *text(uint64_t at) { return (const char *)(uintptr_t)at; }

// 1 when name is a piece of the set that ends in part ("_Upper" or "_Lower"; NULL: either)
static int of_the_set(const char *name, const char *part) {
    if (strncmp(name, SET_PREFIX, sizeof SET_PREFIX - 1)) return 0;
    name += sizeof SET_PREFIX - 1;
    while (*name >= '0' && *name <= '9') name++;
    return part ? !strcmp(name, part) : !strcmp(name, "_Upper") || !strcmp(name, "_Lower");
}

static void worn_hook(Cpu *c, int worn, int bare) {
    const char *part = strrchr(text(c->x[bare]), '_');
    if (part && c->x[worn] && of_the_set(text(c->x[worn]), part)) c->x[worn] = c->x[bare];
}

// X9 the series asked for, X8 the piece's; the piece's actor is on the stack
static void series_hook(Cpu *c) {
    if (strcmp(text(c->x[9]), "Naked")) return;
    uint64_t actor = LD64(c->sp), name = actor ? LD64(actor + ACTOR_NAME) : 0;
    if (name && of_the_set(text(name), NULL)) c->x[8] = c->x[9];
}

// The sites call these by guest address (recomp/patches.py @call): page +0x7d0..0x7ef, on 1.2.1 main+0x472b7d0, on
// 1.4.3 main+0x3adf7d0
void f_700472b7d0(Cpu *c) { worn_hook(c, 9, 10); }
void f_700472b7e0(Cpu *c) { series_hook(c); }
void f_7003adf7d0(Cpu *c) { worn_hook(c, 10, 9); }
void f_7003adf7e0(Cpu *c) { series_hook(c); }

void zgw_clothes_step(void) {
    static _Atomic int on = -1;
    int want = mods_code_patch_on(MOD_PATCH_NEW_CLOTHES);
    if (atomic_exchange(&on, want) == want) return;
    rt_patch_switch(rt_patch_set("new_clothes"), want);
    if (want) rt_log("zgw clothes: people react to the Princess' New Clothes");
}
