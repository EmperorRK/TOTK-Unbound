// Perfect dodge window (TOTK_DODGE_WINDOW, per cent) and its slow motion (TOTK_DODGE_SLOWDOWN).
//
// The game's attack manager keeps a record for everyone who is under attack: who attacks, the attack's direction, and a
// bit that says the hit is near enough for a perfect dodge. The bit comes on 0.2 to 0.35 s before the hit. A hop looks at
// it once, as it starts: if it is on and the hop's way fits the attack, the game slows the world down and lets Link answer
// with a flurry rush. All times here are the world's, so the window is as long at every frame rate.
//
// Above 100 % a hop that started a little before the bit came on counts too: when it comes on, the same steps are done
// here that the hop's node does. Below 100 % the manager's own switch for "no dodge counts" is held on for the first part
// of the window, so the hop has to come nearer to the hit; at 0 % it stays on.
#include "dodge_window.h"

#include <stddef.h>

#include "cfg.h"
#include "frame_rate.h"
#include "host.h"
#include "hostfn.h"
#include "layout.h"
#include "platform/platform.h"
#include "tap_sprint.h"

enum { WINDOW_US = 300000, SHORTEST_US = 200000, SAME_US = 100000 };   // the game's window as a rule and at its shortest; the
                                                                       // bit blinks within one attack

int dodge_window_step(DodgeWindow *d, int64_t now, double share, int hop, int open) {
    if (now < d->now) *d = (DodgeWindow){0};   // another world
    d->now = now;
    if (hop && hop != d->hop) d->hopped = now, d->kind = hop, d->fresh = 1;
    d->hop = hop;
    int opens = open && !d->open && now >= d->same;
    d->open = open;
    if (opens) {
        d->opened = now;
        d->shut = share < 1 ? now + (int64_t)((1 - share) * SHORTEST_US) : now;
        d->same = d->shut + SAME_US;
    }
    if (open && d->same < now + SAME_US) d->same = now + SAME_US;
    if (share <= 0) return DODGE_SHUT;
    if (share < 1) return now < d->shut ? DODGE_SHUT : DODGE_LEAVE;
    return open && d->fresh && d->hopped < d->opened && (double)(d->opened - d->hopped) <= (share - 1) * WINDOW_US ? DODGE_GIVE : DODGE_LEAVE;
}

// ---- the game's side. Addresses in main, the same functions on both versions
typedef struct {
    uint32_t manager;            // the pointer to the attack manager
    uint32_t record, attacker;   // (Link's sensor): his record or 0; (record): the handle of who attacks
    uint32_t side, back;         // (Link): a side hop, a backflip fits the attack, and it is not the one dodged last
    uint32_t slowed;             // (): the world is slowed already
    uint32_t dodged, note;       // (player, handle): marks the record as dodged; (7): what the hop's node tells at the end
    uint32_t slow;               // in the player component: the request for slow motion
} Game;
static const Game g121 = {0x46af328, 0x6a1bb0, 0x848f8c, 0x1727760, 0x17277f0, 0x11e0b3c, 0x1623b0c, 0x1725080, 0x130c};
static const Game g143 = {0x3a64670, 0x1b86918, 0x4640c4, 0x1d0a8e0, 0x1d0a990, 0xcdc9a8, 0x1bd0f04, 0x1d05c50, 0x1318};

enum { PARTS = 0x228, SENSOR = 0x268, PLAYER = 0x3a8 };           // an actor's components; two of them
enum { LIST = 0x31a8, NEVER = 0x290 };                            // the records in the manager; in them the switch
enum { BITS = 0x2c, CAN_DODGE = 1, HAS_DODGED = 2 };              // in a record
enum { BUSY = 0xadb, BUSY_BITS = 5, STATE = 0xadc, DODGES = 0x4000 };   // in the player component, as the node tests and sets them
enum { SLOW_KIND = 0, SLOW_TIME = 4, SLOW_ON = 8, SLOW_NEW = 9, KIND_DODGE = 3, KIND_NONE = 0x11 };   // in the request
enum { SLOW_RUNS = 0xc, SLOW_SIZE = 0x10 };                       // behind it: the kind that runs now
enum { SIDE_HOP = 8, BACKFLIP = 0xa, GUARDS = 0x41, GUARDS_WALKING = 0x42 };        // what Link does (link_verbs)

static uint64_t pointer(uint64_t base, uint64_t offset) {
    uint64_t p;
    return base && plat_mem_read(base + offset, &p, sizeof p) ? p : 0;
}

// What the hop's node does for a perfect dodge; 0 when one of its conditions fails
static int give(Cpu *c, const Game *g, uint64_t link, uint64_t player, uint64_t record, int kind) {
    if (*(uint8_t *)(player + BUSY) & BUSY_BITS || rt_call(c, MOD_MAIN_BASE + g->slowed, 1, player) & 1) return 0;
    if (!(rt_call(c, MOD_MAIN_BASE + (kind == SIDE_HOP ? g->side : g->back), 1, link) & 1)) return 0;
    uint64_t attacker = rt_call(c, MOD_MAIN_BASE + g->attacker, 1, record), slow = player + g->slow;
    *(uint32_t *)(slow + SLOW_KIND) = KIND_DODGE;
    *(float *)(slow + SLOW_TIME) = -1;
    *(uint8_t *)(slow + SLOW_ON) = 1;
    *(uint8_t *)(slow + SLOW_NEW) = 1;
    rt_call(c, MOD_MAIN_BASE + g->dodged, 2, player, attacker);
    *(uint32_t *)(player + STATE) |= DODGES;
    rt_call(c, MOD_MAIN_BASE + g->note, 1, (uint64_t)7);
    return 1;
}

// Without slow motion: a request the game has not taken up yet is made none, and one that runs is ended by a new request
// for none, which puts the world back to its own speed. Which comes first depends on the order within the frame.
static void no_slow_motion(uint64_t slow) {
    uint32_t *kind = (uint32_t *)(slow + SLOW_KIND);
    uint8_t *on = (uint8_t *)(slow + SLOW_ON), *fresh = (uint8_t *)(slow + SLOW_NEW);
    if (*fresh && *kind == KIND_DODGE) *kind = KIND_NONE, *on = *fresh = 0;
    if (!*fresh && *(uint32_t *)(slow + SLOW_RUNS) == KIND_DODGE) *kind = KIND_NONE, *(float *)(slow + SLOW_TIME) = -1, *on = 0, *fresh = 1;
}

static void dodge_frame(Cpu *c) {
    static DodgeWindow d;
    static uint64_t shut;   // the switch, while it is on because of the setting
    const Game *g = rt_game_version == 121 ? &g121 : rt_game_version == 143 ? &g143 : NULL;
    double share = cfg_double("TOTK_DODGE_WINDOW") / 100;
    int slowdown = cfg_bool("TOTK_DODGE_SLOWDOWN");
    if (!g || (share == 1 && slowdown && !shut)) return;

    uint64_t manager = pointer(MOD_MAIN_BASE, g->manager), never = manager ? manager + LIST + NEVER : 0;
    uint64_t link = frame_player_actor(), parts = pointer(link, PARTS), player = pointer(parts, PLAYER), sensor = pointer(parts, SENSOR);
    int64_t now = frame_step_world_us();
    uint32_t verb[2];
    if (shut && shut != never) shut = 0;   // that manager is gone
    if (!never || !plat_mem_readable(never, 1) || !player || !sensor || now < 0 || !link_verbs(verb) || !plat_mem_readable(player + g->slow, SLOW_SIZE)) {
        if (shut) *(uint8_t *)shut = 0, shut = 0;
        return;
    }
    uint64_t record = rt_call(c, MOD_MAIN_BASE + g->record, 1, sensor);
    int bits = record ? *(uint8_t *)(record + BITS) : 0;
    int hop = verb[0] == SIDE_HOP || verb[0] == BACKFLIP ? (int)verb[0] : 0;
    switch (dodge_window_step(&d, now, share, hop, bits & CAN_DODGE)) {
    case DODGE_SHUT:
        if (!*(uint8_t *)never) *(uint8_t *)never = 1, shut = never;
        break;
    case DODGE_GIVE:
        if (bits & HAS_DODGED) d.fresh = 0;
        else if ((hop || verb[0] == GUARDS || verb[0] == GUARDS_WALKING) && give(c, g, link, player, record, d.kind)) {
            d.fresh = 0;
            rt_log("perfect dodge: a hop %.2f s before the game's window counts", (double)(d.opened - d.hopped) / 1e6);
        }
        // fall through
    default:
        if (shut) *(uint8_t *)shut = 0, shut = 0;
    }
    if (!slowdown) no_slow_motion(player + g->slow);
}

void dodge_window_guest(Cpu *c) {
    static PlatMutex lock = PLAT_MUTEX_INIT;   // more than one game thread reads the pad
    if (!plat_mutex_trylock(&lock)) return;
    dodge_frame(c);
    plat_mutex_unlock(&lock);
}
