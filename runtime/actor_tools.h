// What the actor watcher does to one loaded actor (actor_tools.c): freeze, hide, move and delete it,
// and change its health.
#pragma once
#include "actors.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { ACTOR_DO_FREEZE, ACTOR_DO_THAW, ACTOR_DO_HIDE, ACTOR_DO_SHOW, ACTOR_DO_DELETE, ACTOR_DO_MOVE,
       ACTOR_DO_LIFE, ACTOR_DO_HEAL, ACTOR_DO_KILL };   // life: to pos[0]; heal: to its full health
int actor_tools_do(int what, ActorRef r, const float pos[3]);   // queued for the game thread; pos for a move and life, else NULL.
                                                                // 0 when the queue is full
int actor_tools_frozen(ActorRef r);
int actor_tools_hidden(ActorRef r);
// Whether its health can be changed: ACTOR_LIFE_CAN for an enemy or animal with life left; ACTOR_LIFE_STAGED for a boss
// whose fight goes by stages, which a change could leave stuck; ACTOR_LIFE_NO_KILL for a Stalnox, whose health can be
// changed but which the game keeps at 1 until its eye is destroyed; ACTOR_LIFE_NONE for all others
enum { ACTOR_LIFE_NONE, ACTOR_LIFE_CAN, ACTOR_LIFE_NO_KILL, ACTOR_LIFE_STAGED };
int actor_tools_life(const ActorInfo *e);
int actor_tools_held(void);               // how many actors are frozen or hidden here
void actor_tools_release_all(void);       // wake and show them all again (the watcher switched off)
int actor_tools_is_link(ActorRef r);      // Link and what he carries are never touched

int actor_tools_command(const char *line);   // an input script's ACTOR line; 0 when it is not one
void actor_tools_guest(struct Cpu *c);       // once per game pad read (ov_input.c npad_states): does the work

#ifdef __cplusplus
}
#endif
