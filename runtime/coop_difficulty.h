// Enemies that grow with the number of players: the room's rules, and what they make of a hit (coop_difficulty.c).
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { COOP_DIFFICULTY_MOST = 200 };                 // percent for each player after the first

int coop_difficulty_rules(int health, int damage);   // the room's, in percent; 0: refused, one is out of range
void coop_difficulty_players(int n);                 // how many play in the room, this game included; 0: no session
void coop_difficulty_alone(int yes);                 // Link is in a place that each game keeps to itself
void coop_difficulty_now(int *health, int *damage);  // the room's rules, in percent
float coop_difficulty_health(void);                  // how many times the health enemies seem to have here and now; 1: the game's own
float coop_difficulty_damage(void);                  // how many times the damage Link takes
int32_t coop_difficulty_enemy(uint64_t enemy, int32_t damage);   // what a hit takes off an enemy's own health; any thread

#ifdef __cplusplus
}
#endif
