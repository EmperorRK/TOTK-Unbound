// Blows on this game's Link that do not come from an enemy of the game (coop_strike.c).
#pragma once
#include <stdint.h>
typedef struct Cpu Cpu;
// friends: another player's, so his armour takes nothing off it, and a duel's end follows when it takes his last life. from: where it comes from; vel: its speed towards Link; power quarter hearts times factor; the others as the game has them.
typedef struct { float from[3], vel[3], factor, impulse; int type, intensity, knock, power; uint64_t attr; uint32_t elem; int friends; } CoopHit;
int coop_strike(const float from[3], int quarters);   // a sword's blow; 0: the game's damage step is not ours here
int coop_strike_duel(const float from[3], int quarters);   // the same from another player
int coop_strike_as(const CoopHit *hit);
int coop_strike_damage(int quarters);                 // what a hit takes off his life: more when it is a friend's fixed blow
int coop_strike_friends(void);                        // the blow he takes now is another player's
void coop_strike_step(Cpu *c);                        // coop_hooks.c: before the game takes the hits an actor got
void coop_duel_tick(int me);                          // the game thread: the other players' weapons, with player duels on
