// The Cheats tab's "Link and enemies" group (player_cheats.c, docs/cheats-native.md "Link and enemies").
#pragma once
#include "actors.h"

#ifdef __cplusplus
extern "C" {
#endif

// What the buttons and the four "now" sliders ask for; the game's own update of Link does it on its next step, so a
// request made while the menu holds the game waits for the menu to close.
typedef enum {
    PC_HEAL,          // hearts and stamina full
    PC_KILL,          // damage that empties Link's hearts: the game's own defeat, a fairy may still help
    PC_ENEMIES,       // the same for the enemies around Link
    PC_LIFE,          // hearts now, in quarters
    PC_MAX_LIFE,      // heart containers, in quarters (whole hearts, 3 to 40)
    PC_STAMINA,       // stamina now, 1000 a wheel
    PC_MAX_STAMINA,   // stamina wheels, 1000 a wheel (1 to 3 in fifths)
    PC_REQUESTS
} PlayerCheat;

typedef struct {
    int life, max_life, broken;        // quarter hearts; broken: taken by gloom
    float stamina, max_stamina;        // 1000 a wheel; max_stamina 0 while it is not known yet
} PlayerStats;

int player_cheats_supported(void);     // 1 when this build has the sites
void player_cheats_request(PlayerCheat what, float value);
int player_cheats_command(const char *text);   // the input script's CHEAT line: "heal", "life 6", ...; 0 when unknown
int player_cheats_stats(PlayerStats *out);     // Link's values; 0 before a save is loaded

// The health of one loaded actor (actor_tools.c): kept until that actor's own next step does it, so it waits while the
// menu holds the game or the game does not run the actor. A new request for the same actor takes the place of the old.
enum { ACTOR_LIFE_SET = 1, ACTOR_LIFE_FULL, ACTOR_LIFE_KILL };
int player_cheats_actor_life(ActorRef r, int what, int value);      // value for ACTOR_LIFE_SET; 0 when too many wait
int player_cheats_actor_waits(ActorRef r, int *value);              // what waits for this actor, 0 nothing
void player_cheats_actor_prune(void);                               // the game's pad thread: forgets actors that are gone
int player_cheats_staged(const char *name);    // an enemy whose fight goes by stages of a story step: health left alone

int player_cheats_damage_on(void);     // the damage dealt is not the game's own
void player_cheats_init(void);         // from native_cheats_init / native_cheats_frame
void player_cheats_frame(void);
void player_cheats_drops(void);        // from spawner_guest: hands the copies of dropped items to the spawner

#ifdef __cplusplus
}
#endif
