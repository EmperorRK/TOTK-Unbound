// Poses of the inventory's Link on the armour screen.
//
// An actor plays its animations by command: a name its animation graph knows. When the graph does not know the name, the
// game looks for a loaded animation of that name and plays that. The inventory's Link loads the player's animation
// files, which hold the selfie poses though his own graph has no command for them, and ZGW's wheel poses with ZGW on. So
// a pose needs the game's own play call and nothing else: no changed file, and the mod's cloth and eyes go on.
//
// The play call (1.2.1 main+0x6b4fd0, 1.4.3 main+0x4dc628) takes a request: the actor, the name, the slot, the speed, a
// start frame and a blend time (below 0: as the graph has it). Face, body and skin have a slot each; the body's is the
// one that plays STANCE. What plays now is the name in the slot's controller. The script of the inventory's Link asks for STANCE in every frame, and the
// game leaves that out while STANCE is the name of what plays. So a pose takes that name as soon as it plays: the slot
// gets a pointer to `named`, a text only this file has, which also tells a pose that still plays from the game's own stance.
// Should the game play something else, the pose is played again, a little later, so that the two can never take turns
// every frame.
//
// Everything here runs on the main thread between frames, apart from the choice, which comes from the input poll.
#include "inv_pose.h"

#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "cfg.h"
#include "cpu.h"
#include "host.h"
#include "inv_cam.h"
#include "layout.h"
#include "zgw_play.h"
#include "platform/platform.h"

enum {
    ACTOR_PARTS = 0x228, PART_AS = 0x40, AS_HOLDER = 0x18, HOLDER_PLAYER = 0x18,   // actor -> its animation player
    PLAYER_SLOTS = 0x18, PLAYER_SLOT = 0x20, SLOT_SIZE = 0x48, PLAYER_GRAPHS = 0x60,
    SLOT_COMMAND = 0x10,        // in a slot's controller: the name of what plays
    GRAPHS_N = 8, GRAPHS_AT = 0x10, GRAPH_ANIMS = 0x28,
    ANIMS_FIND = 0x18,          // virtual: (animations, kind, name) -> place, bit 15 set when there is none; kind 0: bones
};
#define STANCE "PauseMenuWait"
#define AGAIN_NS 250000000ull

typedef struct {
    uint64_t actor, name;
    int32_t slot;
    float speed, start, blend;
    uint8_t unless_playing, flags[7];
    uint64_t node;              // the script node it comes from, for the game's log
} PlayRequest;
_Static_assert(sizeof(PlayRequest) == 0x30 && offsetof(PlayRequest, unless_playing) == 0x20, "the game's layout");

static const char *const GAME_POSES[] = {"RaiseHandL", "OnthehipHandR", "LookUpNear", "LookUpFar", "LookDownNear", "LookDownFar",
                                         "SwordNoShield", "Sword", "Lsword", "Spear", "Bow"};
#define N_GAME ((int)(sizeof GAME_POSES / sizeof GAME_POSES[0]))
#define N_ZGW ZGW_POSES_MAX     // size of the ZGW catalog, when present
#define N_ALL (N_GAME + N_ZGW)

// The game keeps the pointer to a command's name while it plays, so the names stay where they are.
static char names[N_ALL][40];
static uint16_t found[N_ALL];      // actual discovered slots, 1 + index in names (main thread only)
static int n_available, n_names;
static uint16_t eligible[N_ALL];   // non-neutral choices, ordered; protected by choice_lock
static int omit_neutral;
static uint16_t replacement_neutral;
static PlatMutex choice_lock = PLAT_MUTEX_INIT;
static char named[] = STANCE;
static atomic_int n_found, chosen;
static _Atomic uint64_t chosen_ns;

static struct {
    uint64_t doll;
    int pose;                   // what we played on it, 0 nothing
    int looked;                 // its animations were listed
    unsigned cfg_seen;
    int body;                   // 1 + the body's slot, 0 not known yet
    uint64_t next;              // not before this
    int again;
} on;

int inv_pose_count(void) { return atomic_load(&n_found); }
static int chosen_id(void) { return atomic_load(&chosen); }
int inv_pose_now(void) {
    const int id = chosen_id();
    if (!id) return 0;
    int rank = 0;
    plat_mutex_lock(&choice_lock);
    for (int i = 0; i < inv_pose_count(); i++) if (eligible[i] == id) { rank = i + 1; break; }
    plat_mutex_unlock(&choice_lock);
    return rank;
}
uint64_t inv_pose_chosen_ns(void) { return atomic_load(&chosen_ns); }

void inv_pose_choose(int by) {
    plat_mutex_lock(&choice_lock);
    const int count = inv_pose_count(), was = chosen_id();
    int index = -1, now = 0;
    for (int i = 0; i < count; i++) if (eligible[i] == was) { index = i; break; }
    if (!by && count && omit_neutral) now = replacement_neutral;
    if (by && count) {
        // With a replacement neutral, cycle contains only available poses; zero is never a selectable step.
        if (omit_neutral) {
            int to = index < 0 ? (by > 0 ? 0 : count - 1) : ((index + by) % count + count) % count;
            now = eligible[to];
        } else {
            int to = ((index + 1 + by) % (count + 1) + count + 1) % (count + 1);
            now = to ? eligible[to - 1] : 0;
        }
    }
    atomic_store(&chosen_ns, plat_now_ns());
    atomic_store(&chosen, now);
    plat_mutex_unlock(&choice_lock);
}

// The discovered slots never change identity. Reconfiguring the list cannot make an old rank refer to a different pose.
static void refresh_choices(void) {
    uint16_t next[N_ALL];
    int n = 0;
    uint16_t first_favorite = 0;
    const int has_favorites = zgw_inventory_favorites_active();
    if (!(has_favorites && cfg_bool("TOTK_INV_POSE_IGNORE_VANILLA")))
        for (int j = 0; j < n_available; j++) if (found[j] <= N_GAME) next[n++] = found[j];
    uint8_t pick[ZGW_POSES_MAX];
    int catalog = zgw_pose_catalog_count(), count = zgw_pose_ordered(1, 0, pick);
    if (catalog) {
        for (int i = 0; i < count; i++) {
            const char *id = zgw_pose_catalog_id(pick[i]);
            for (int j = 0; j < n_available; j++) {
                const int k = found[j] - 1;
                if (k >= N_GAME && !strcmp(names[k] + sizeof("ZGW_Selfie_SP_") - 1, id)) {
                    next[n++] = found[j];
                    if (!first_favorite && has_favorites) first_favorite = found[j];
                    break;
                }
            }
        }
    } else if (!*cfg_value("TOTK_ZGW_INVENTORY_POSES")) {
        for (int j = 0; j < n_available; j++) if (found[j] > N_GAME) next[n++] = found[j];
    }
    plat_mutex_lock(&choice_lock);
    int keep = 0, was = chosen_id();
    for (int i = 0; i < n; i++) keep |= next[i] == was;
    const uint16_t replacement = has_favorites && cfg_bool("TOTK_INV_POSE_IGNORE_NEUTRAL") ? first_favorite : 0;
    if (!replacement && omit_neutral) atomic_store(&chosen, 0);
    else if (!keep) atomic_store(&chosen, replacement);
    memcpy(eligible, next, (size_t)n * sizeof next[0]);
    replacement_neutral = replacement;
    omit_neutral = replacement != 0;
    atomic_store(&n_found, n);
    plat_mutex_unlock(&choice_lock);
}

// `named` and `names` live in host static storage, which sits below 4 GiB in a non-PIE Linux build, so do not gate
// reads on >= 4 GiB; plat_mem_read already rejects addresses below 0x10000 without faulting.
static int read_ok(uint64_t a, void *out, size_t n) { return plat_mem_read(a, out, n); }
static uint64_t read_ptr(uint64_t a) {
    uint64_t p = 0;
    return read_ok(a, &p, sizeof p) ? p : 0;
}

static uint64_t player_of(uint64_t actor) {
    return read_ptr(read_ptr(read_ptr(read_ptr(actor + ACTOR_PARTS) + PART_AS) + AS_HOLDER) + HOLDER_PLAYER);
}

// Where a slot's controller keeps the name of what plays.
static uint64_t command_at(uint64_t player, int slot) {
    const uint64_t control = read_ptr(read_ptr(player + PLAYER_SLOT) + SLOT_SIZE * (uint64_t)slot);
    return control ? control + SLOT_COMMAND : 0;
}

// What a slot plays; 0 while nothing does.
static int playing(uint64_t player, int slot, char out[64]) {
    int32_t slots = 0;
    out[0] = 0;
    if (!read_ok(player + PLAYER_SLOTS, &slots, 4) || slot >= slots) return 0;
    const uint64_t name = read_ptr(command_at(player, slot));
    for (int i = 0; name && i < 63 && read_ok(name + (uint64_t)i, out + i, 1) && out[i]; i++) out[i + 1] = 0;
    return out[0] != 0;
}

static void find_body(uint64_t player) {
    char runs[64];
    for (int i = 0; i < 16 && !on.body; i++)
        if (playing(player, i, runs) && !strcmp(runs, STANCE)) on.body = i + 1;
    if (on.body) rt_log("inventory poses: the body is slot %d", on.body - 1);
    static uint64_t told;
    if (on.body || told == player) return;
    told = player;
    for (int i = 0; playing(player, i, runs); i++) rt_log("inventory poses: slot %d plays %s", i, runs);
}

// Which poses the actor's animation files hold.
static int look_for_poses(Cpu *c, uint64_t player) {
    static _Alignas(16) uint64_t text;
    if (!names[0][0]) {
        for (int i = 0; i < N_GAME; i++) snprintf(names[i], sizeof names[i], "SelfCameraPose_%s", GAME_POSES[i]);
        int n = zgw_pose_catalog_count();
        if (n) {
            for (int i = 0; i < n; i++)
                snprintf(names[N_GAME + i], sizeof names[0], "ZGW_Selfie_SP_%s", zgw_pose_catalog_id(i));
        } else {
            n = 99;  // stock numeric fallback
            for (int i = 0; i < n; i++)
                snprintf(names[N_GAME + i], sizeof names[0], "ZGW_Selfie_SP_%03d", i + 1);
        }
        n_names = N_GAME + n;
    }
    const uint64_t graphs = read_ptr(player + PLAYER_GRAPHS), list = read_ptr(graphs + GRAPHS_AT);
    int32_t n_graphs = 0;
    if (!list || !read_ok(graphs + GRAPHS_N, &n_graphs, 4) || n_graphs <= 0) return 0;
    uint16_t have[N_ALL];
    int n = 0, game = 0;
    for (int i = 0; i < n_names; i++) {
        int is = 0;
        for (int g = 0; g < n_graphs && g < 8 && !is; g++) {
            const uint64_t anims = read_ptr(read_ptr(list + 8 * (uint64_t)g) + GRAPH_ANIMS), find = read_ptr(read_ptr(anims) + ANIMS_FIND);
            if (!find) continue;
            text = (uint64_t)(uintptr_t)names[i];
            is = !(rt_call(c, find, 3, anims, (uint64_t)0, (uint64_t)(uintptr_t)&text) & 0x8000);
        }
        if (is) have[n++] = (uint16_t)(i + 1), game += i < N_GAME;
    }
    if (n != n_available || memcmp(have, found, (size_t)n * sizeof have[0])) {
        memcpy(found, have, (size_t)n * sizeof have[0]);
        n_available = n;
        rt_log("inventory poses: %d of the game, %d of ZGW", game, n - game);
    }
    on.cfg_seen = cfg_set_version();
    refresh_choices();
    return 1;
}

static int play(Cpu *c, uint64_t actor, const char *name) {
    static _Alignas(16) PlayRequest r;
    r = (PlayRequest){.actor = actor, .name = (uint64_t)(uintptr_t)name, .slot = on.body - 1, .speed = 1, .start = -1, .blend = -1};
    return (int)(rt_call(c, MOD_MAIN_BASE + (RT_V143 ? 0x4dc628ull : 0x6b4fd0ull), 2, (uint64_t)(uintptr_t)&r, (uint64_t)0) & 1);
}

static void step(Cpu *c, uint64_t doll) {
    const uint64_t player = player_of(doll), now = plat_now_ns();
    char runs[64];
    if (player && !on.body) find_body(player);
    if (!on.body || !playing(player, on.body - 1, runs)) return;   // he is still loading
    if (!on.looked) {
        if (!(on.looked = look_for_poses(c, player))) return;
    } else if (on.cfg_seen != cfg_set_version()) {
        on.cfg_seen = cfg_set_version();
        refresh_choices();
    }
    const uint64_t at = command_at(player, on.body - 1);
    const int want = inv_armor_rows() ? chosen_id() : 0, held = on.pose && read_ptr(at) == (uint64_t)(uintptr_t)named;
    if (!want) {
        if (!on.pose) return;
        if (held) play(c, doll, STANCE);
        rt_log("inventory poses: back to the game's stance");
        on.pose = 0, on.again = 0;
        return;
    }
    if (on.pose == want && (held || now < on.next)) return;
    const char *name = names[want - 1];
    const int ok = play(c, doll, name) && playing(player, on.body - 1, runs) && !strcmp(runs, name);
    if (ok) ST64(at, (uint64_t)(uintptr_t)named);
    if (on.pose != want) on.again = 0, rt_log("inventory poses: %d of %d, %s%s", inv_pose_now(), inv_pose_count(), name, ok ? "" : ", refused by the game");
    else if (on.again++ < 3) rt_log("inventory poses: %s again%s", name, ok ? "" : ", refused by the game");
    on.pose = want, on.next = now + AGAIN_NS;
}

void inv_pose_frame(Cpu *c) {
    const uint64_t doll = inv_doll();
    if (doll != on.doll) {
        if (!doll) {
            plat_mutex_lock(&choice_lock);
            if (omit_neutral) atomic_store(&chosen, 0);
            plat_mutex_unlock(&choice_lock);
        }
        memset(&on, 0, sizeof on), on.doll = doll;
    }
    if (!doll || (!on.pose && !inv_armor_rows())) return;
    uint64_t keep[19];
    memcpy(keep, c->x, sizeof keep);
    step(c, doll);
    memcpy(c->x, keep, sizeof keep);
    c->x[0] = c->x[19];
}
