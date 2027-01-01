// The host may let enemies grow with the number of players: so many percent more health, and so much more damage to Link, for
// each player after the first. The room tells every game its rules ("~rules", docs/online-protocol.md); a guest's own settings
// do not count. player_cheats.c applies them where the game takes a frame's damage off a life.
//
// An enemy's health stays as the game made it, and hits take less of it instead: health bars, a boss's stages and what the
// games tell each other of a life (coop_foes.c) need no change. A blow is made smaller only in the game of whoever struck it.
// The others hear of the health that is gone, and take that off directly.
#include "coop_difficulty.h"

#include "host.h"
#include "platform/platform.h"

enum {
    ENEMIES = 64,
    WHOLE = 10000,   // no weapon does as much: the game or a cheat ends a life with it, and it is left as it is
};

static int health, damage, players, alone;   // atomic, each by itself

static int get(const int *p) { return __atomic_load_n(p, __ATOMIC_RELAXED); }
static void set(int *p, int v) { __atomic_store_n(p, v, __ATOMIC_RELAXED); }

int coop_difficulty_rules(int h, int d) {
    if (h < 0 || h > COOP_DIFFICULTY_MOST || d < 0 || d > COOP_DIFFICULTY_MOST) return 0;
    if (h != get(&health) || d != get(&damage))
        rt_log("coop: for each player after the first, enemies have %d%% more health and Link takes %d%% more damage", h, d);
    set(&health, h), set(&damage, d);
    return 1;
}
void coop_difficulty_players(int n) { set(&players, n); }
void coop_difficulty_alone(int yes) { set(&alone, yes); }
void coop_difficulty_now(int *h, int *d) { *h = get(&health), *d = get(&damage); }

static float times(const int *percent) {
    int more = get(&players) - 1;
    return more > 0 && !get(&alone) ? 1 + (float)get(percent) / 100 * (float)more : 1;
}
float coop_difficulty_health(void) { return times(&health); }
float coop_difficulty_damage(void) { return times(&damage); }

// What is left of a hit under one point is kept for the enemy's next, or many small hits would do nothing. An entry outlives its
// enemy; another one at the same address gets less than one point from it.
int32_t coop_difficulty_enemy(uint64_t enemy, int32_t hit) {
    static struct { uint64_t enemy, at; float part; } kept[ENEMIES];
    static uint64_t hits;
    static PlatMutex lock = PLAT_MUTEX_INIT;
    float by = coop_difficulty_health();
    if (hit <= 0 || hit >= WHOLE || by <= 1) return hit;
    plat_mutex_lock(&lock);
    int k = 0;
    for (int i = 0; i < ENEMIES; i++) {
        if (kept[i].enemy == enemy) { k = i; break; }
        if (kept[i].at < kept[k].at) k = i;
    }
    if (kept[k].enemy != enemy) kept[k].enemy = enemy, kept[k].part = 0;
    kept[k].at = ++hits;
    float less = (float)hit / by + kept[k].part;
    int32_t whole = (int32_t)(less + 1e-3f);
    kept[k].part = less > (float)whole ? less - (float)whole : 0;
    plat_mutex_unlock(&lock);
    return whole;
}
