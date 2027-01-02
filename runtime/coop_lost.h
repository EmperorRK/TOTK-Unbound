// What a lost duel does to this game's Link (coop_lost.c).
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

int coop_lost_blow(void);         // a friend's blow takes his last life now (worker threads): 1, he keeps a quarter heart
void coop_lost_tick(int in_world);   // the game thread, every frame
int coop_lost_respawns(void);     // any thread: the setting is respawn, so the overlay may have to say YOU LOST
int coop_lost_down(void);         // any thread: he lies there until he comes back on the spot
int coop_lost_safe(void);         // any thread: no blow of a friend counts now: he is down, or up again only just
float coop_lost_words(void);      // any thread: how much of YOU LOST the overlay shows, 0 to 1; the Game Over screen has its own

const char *coop_lost_text(void);   // any thread: YOU LOST in the game's language, in English when its Game Over font lacks a letter

#ifdef __cplusplus
}
#endif
