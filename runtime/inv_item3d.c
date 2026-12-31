// The item in hand of our inventory screens in 3D: an actor of the item, made with the game's own create call as the
// spawner does (spawner.c has the call and its arguments), whose model is moved into the scene the inventory's Link stands
// in. What it needs for that is what the game does with each thing it gives this Link to hold (1.2.1 main+0xd38c40, 1.4.3 main+0x1b5b7a8):
//   - the model component, the second pointer of the actor's components (+0x228), says through its table (+0xe8) what holds
//     its models; set_scene moves those to a scene
//   - the scene is in the list at +0x48 (entries of 0x60 bytes, their number at +0x40) of the object `scenes` points to: the
//     second entry, or the first when there is one
//   - the component at +0x298 is set to go on while the game stands still, the bodies (the component at +0x280) are taken out
//   - two bits of the actor (+0x5ac, 1 and 4) let it start at all: with the inventory open the game holds back every kind of
//     actor without them (its check, 1.2.1 main+0xd36898, 1.4.3 main+0x54dd80), and what has not started is not drawn
// The item stands far above Link, so the camera sees one of the two. Only one is there at a time: it is taken away before
// the next one is made, and when the screen is left. An item the game has no actor for keeps its flat picture.
#include "inv_item3d.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "armor_sets.h"
#include "cpu.h"
#include "fs.h"
#include "host.h"
#include "layout.h"
#include "platform/platform.h"

typedef struct { uint64_t create, manager, remove, scenes, set_scene, go_on, bodies; } Game;
static const Game g121 = {0xAB92CC, 0x4722920, 0x83AA68, 0x4726148, 0xcc423c, 0x6e2204, 0xd99bac},
                  g143 = {0x599670, 0x3AD7450, 0x63BAA8, 0x3adade8, 0x585d58, 0x4ec448, 0x8576b4};
static const Game *game(void) { return rt_game_version == 121 ? &g121 : rt_game_version == 143 ? &g143 : NULL; }
int inv_item3d_supported(void) { return game() != NULL; }

const double INV_ITEM3D_AT[3] = {0, 40, 0};
enum { NAME = 64, NAMES = 512 };
#define SETTLE_NS 0ull            // spawn immediately on hover so 3D items appear in their end state right away
#define APPEAR_NS 5000000000ull   // longer than any item takes; after that it has none
#define ASKED_NS 300000000ull     // the screen asks with every picture; it is gone after this

static PlatMutex lock = PLAT_MUTEX_INIT;
static char want[NAME];           // under lock, with the next two
static uint64_t want_since, want_seen;
static struct { char actor[NAME]; double middle[3], radius; uint64_t since, at; } shown;   // under lock

// The main loop's own.
static struct { char name[NAME]; uint64_t preactor, actor, asked; int placed; } now;
static char none[NAMES][NAME];    // the game made no actor of these
static int n_none;

static uint64_t ptr(uint64_t a) {
    uint64_t v = 0;
    return a >= 0x10000 && plat_mem_read(a, &v, 8) && v >= 0x10000 ? v : 0;
}
static int is_actor(uint64_t actor, const char *name) {   // it still is the one that was made
    char got[NAME] = "";
    const uint64_t p = ptr(actor + 0x218);
    return p && plat_mem_read(p, got, sizeof got - 1) && !strcmp(got, name);
}

void inv_item3d_want(const char *actor) {
    const uint64_t t = plat_now_ns();
    plat_mutex_lock(&lock);
    if (!actor || !actor[0]) want[0] = 0;
    else if (strcmp(want, actor)) snprintf(want, sizeof want, "%s", actor), want_since = t;
    want_seen = t;
    plat_mutex_unlock(&lock);
}
float inv_item3d_shown(const char *actor) {
    plat_mutex_lock(&lock);
    const float on = shown.actor[0] && !strcmp(shown.actor, actor) ? 1.f : 0.f;
    plat_mutex_unlock(&lock);
    return on;
}
int inv_item3d_failed(const char *actor) {
    plat_mutex_lock(&lock);
    int is = 0;
    for (int i = 0; i < n_none && !is; i++) is = !strcmp(none[i], actor);
    plat_mutex_unlock(&lock);
    return is;
}
uint64_t inv_item3d_place(double middle[3], double *radius) {
    plat_mutex_lock(&lock);
    const uint64_t is = shown.actor[0] ? shown.at : 0;
    if (is) memcpy(middle, shown.middle, sizeof shown.middle), *radius = shown.radius;
    plat_mutex_unlock(&lock);
    return is;
}

static uint64_t call(Cpu *c, uint64_t f, uint64_t a, uint64_t b) {   // on a frame of its own, every register put back
    Cpu keep = *c;
    c->sp = (c->sp - 0x400) & ~15ull;
    const uint64_t r = rt_call(c, f, 2, a, b);
    *c = keep;
    return r;
}

static void make(Cpu *c, const Game *g, const char *actor) {
    static _Alignas(16) uint8_t args[4][0x100];
    static char names[4][NAME];   // the game reads both after the call
    static unsigned turn;
    const uint64_t manager = ptr(MOD_MAIN_BASE + g->manager);
    if (!manager) return;
    uint8_t *arg = args[turn & 3];
    char *name = names[turn++ & 3];
    snprintf(name, NAME, "%s", actor);
    memset(arg, 0, sizeof args[0]);
    float *f = (float *)arg;
    for (int i = 0; i < 3; i++) f[i] = (float)INV_ITEM3D_AT[i], f[3 + 4 * i] = 1, f[12 + i] = 1;
    *(uint64_t *)(arg + 0x40) = (uint64_t)(uintptr_t) "";
    arg[0x90] = 1;   // as for the fairy beside the inventory's Link
    Cpu keep = *c;
    const uint64_t sp = (c->sp - 0x400) & ~15ull;
    uint64_t *stack = (uint64_t *)(uintptr_t)sp;
    memset(stack, 0, 0x60);
    stack[1] = sp + 0x40, stack[2] = sp + 0x48, stack[10] = (uint64_t)(uintptr_t)name;
    c->sp = sp;
    const int ok = (int)(rt_call(c, MOD_MAIN_BASE + g->create, 8, manager, sp + 0x50, (uint64_t)(uintptr_t)arg, 0ull, 1ull, 0ull, 0ull, 0ull) & 1);
    const uint64_t preactor = stack[9];
    *c = keep;
    snprintf(now.name, sizeof now.name, "%s", actor);
    now.preactor = ok ? preactor : 0, now.actor = 0, now.asked = plat_now_ns(), now.placed = 0;
}

static uint64_t scene_entry(const Game *g, int ui) {
    const uint64_t list = ptr(MOD_MAIN_BASE + g->scenes);
    uint32_t count = 0;
    if (!list || !plat_mem_read(list + 0x40, &count, 4)) return 0;
    return ptr(ptr(list + 0x48) + 0x60ull * (ui && count > 1));
}
static uint64_t actor_models(Cpu *c, uint64_t actor) {
    const uint64_t parts = ptr(actor + 0x228), component = ptr(parts + 8);
    return component ? call(c, ptr(ptr(component) + 0xe8), component, 0) : 0;
}

static void take_away(Cpu *c, const Game *g) {
    plat_mutex_lock(&lock);
    shown.actor[0] = 0;
    plat_mutex_unlock(&lock);
    if (now.preactor && !now.actor) return;   // it comes first; then it goes
    if (now.actor && is_actor(now.actor, now.name)) {
        // Pull the outgoing model out of the UI scene before deferred removal so it never renders a frame under the
        // next item's camera or scale.
        if (now.placed) {
            const uint64_t world = scene_entry(g, 0), models = actor_models(c, now.actor);
            if (world && models) call(c, MOD_MAIN_BASE + g->set_scene, models, world);
        }
        call(c, MOD_MAIN_BASE + g->remove, now.actor, 0);
    }
    memset(&now, 0, sizeof now);
}

// Move the model into the inventory's scene and publish its measured box for inv_cam_item_step on this exact frame;
// 0 while the actor has no readable model box yet.
static int place(Cpu *c, const Game *g) {
    const uint64_t parts = ptr(now.actor + 0x228), scene = scene_entry(g, 1), models = actor_models(c, now.actor);
    float middle[3], radius;
    if (!parts || !scene || !models || !inv_model_box(now.actor, middle, &radius)) return 0;
    call(c, MOD_MAIN_BASE + g->set_scene, models, scene);
    const uint64_t motion = ptr(parts + 0x298), bodies = ptr(parts + 0x280);
    if (motion) call(c, MOD_MAIN_BASE + g->go_on, motion, 1);
    if (bodies) call(c, MOD_MAIN_BASE + g->bodies, bodies, 0);
    *(uint32_t *)(now.actor + 0x5ac) |= 1 | 4;
    plat_mutex_lock(&lock);
    snprintf(shown.actor, sizeof shown.actor, "%s", now.name);
    for (int i = 0; i < 3; i++) shown.middle[i] = INV_ITEM3D_AT[i] + middle[i];
    shown.radius = radius, shown.at = now.actor, shown.since = plat_now_ns();
    plat_mutex_unlock(&lock);
    rt_log("item 3d: %s after %.0f ms, radius %.3f", now.name, (double)(plat_now_ns() - now.asked) / 1e6, radius);
    return 1;
}

void inv_item3d_step(Cpu *c) {
    const Game *g = game();
    if (!g) return;
    char name[NAME] = "";
    const uint64_t t = plat_now_ns();
    plat_mutex_lock(&lock);
    const int asked = want[0] && t - want_seen < ASKED_NS && frame_step_world_us() >= 0;
    if (asked && t - want_since >= SETTLE_NS) snprintf(name, sizeof name, "%s", want);
    const int same = asked && !strcmp(want, now.name);
    plat_mutex_unlock(&lock);
    if (now.preactor && !now.actor) {
        const uint64_t a = ptr(now.preactor + 0x20);
        if (a && is_actor(a, now.name)) now.actor = a, now.preactor = 0;
        else if (t - now.asked > APPEAR_NS) rt_log("item 3d: %s never appeared", now.name), now.preactor = 0, now.asked = 0;
    }
    if (now.name[0] && !now.preactor && !now.actor) {   // refused, or it never came
        plat_mutex_lock(&lock);
        if (n_none < NAMES) snprintf(none[n_none++], NAME, "%s", now.name);
        plat_mutex_unlock(&lock);
        rt_log("item 3d: no model of %s", now.name);
        memset(&now, 0, sizeof now);
    }
    if (now.name[0]) {
        if (!same) {
            take_away(c, g);
            if (now.name[0]) return;   // still waiting for the outgoing preactor to land before removing it
        } else {
            if (now.actor && !is_actor(now.actor, now.name)) now.actor = 0, take_away(c, g);
            else if (now.actor && !now.placed) place(c, g) && (now.placed = 1);
            return;
        }
    }
    if (!name[0]) return;
    if (inv_item3d_failed(name)) return;
    // Light of Blessing and Sage's Will carry a bare yellow sphere, and Korok Seed carries a placeholder Palm Fruit;
    // keep their animated / 2D icon art instead.
    if (!strcmp(name, "Obj_DungeonClearSeal") || !strcmp(name, "Obj_SageWill") || !strcmp(name, "Obj_KorokNuts")) {
        plat_mutex_lock(&lock);
        if (n_none < NAMES) snprintf(none[n_none++], NAME, "%s", name);
        plat_mutex_unlock(&lock);
        return;
    }
    char pack[NAME + 32];   // dishes and the sages' vows are no actors
    snprintf(pack, sizeof pack, "Pack/Actor/%s.pack.zs", name);
    if (!romfs_file_exists(pack)) {
        plat_mutex_lock(&lock);
        if (n_none < NAMES) snprintf(none[n_none++], NAME, "%s", name);
        plat_mutex_unlock(&lock);
        return;
    }
    make(c, g, name);
}
