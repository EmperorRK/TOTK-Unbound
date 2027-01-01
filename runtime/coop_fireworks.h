// The other players' fireworks (coop_fireworks.c).
#pragma once
#include "vk_emitters.h"

typedef struct { Emitter e; double clock; } CoopFirework;   // a spot, and the show clock its owner has now
enum { COOP_FIREWORKS = 64 };

void coop_fireworks_tick(double wall);          // the game thread, each frame: says ours
void coop_fireworks_line(const char *line);     // the network thread: another player's
int  coop_fireworks_any(void);                  // any thread: does somebody else have a show?
int  coop_fireworks_list(CoopFirework *out, int cap, double clock);   // the planning thread; clock: our own show's
