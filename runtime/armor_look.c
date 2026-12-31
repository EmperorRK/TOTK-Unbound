// Armor look for TotK 1.2.1 and 1.4.3 (TOTK_ARMOR_LOOK, off by default): each part of Link can show another piece than
// the one he wears.
//
// The game's equip function puts an actor on a slot of an EquipmentUser and writes nothing to GameData, so the worn
// piece stays the worn piece in the save (armor_preview.c does the same to the inventory's Link). But the game takes
// defense, effects and the set bonus from the actors that are on: after each change of clothes one function (1.2.1
// main+0x66be28, 1.4.3 main+0x4997c0) adds them up into the EquipmentUser. So a look goes on in three steps:
//   1. Link has only his own clothes on and they have landed: the totals the game made of them are kept.
//   2. The looks go on through the equip function.
//   3. Whenever the game adds up again with a look on, host_totals puts the kept totals back at that function's end.
//
// The game dresses Link anew by itself: a piece is put on in the inventory, a save loads, an event changes his clothes.
// All of that goes through the equip function, where host_equip sees it and keeps what was asked for. Then the looks come
// off, which is the game's own last calls made again in their order, and it starts at step 1. The order matters for a
// costume, one call that dresses all three parts. A worn costume is put back on whenever another piece takes its own
// part, so that part keeps the costume and only the other two show a look (keeps_own).
#include "armor_look.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "armor_preview.h"
#include "cfg.h"
#include "cpu.h"
#include "host.h"
#include "platform/platform.h"

#if __has_include("patches.h")
#include "patches.h"
#endif

// The EquipmentUser's fields, at the same offsets in both versions
#define SLOT_HEAD 9
#define EU_DEFENSE 0x3f1c        // s32: the three pieces' defense
#define EU_EFFECTS 0x3f24        // s32[4][72]: the levels of each effect, by head, upper, lower and set bonus
#define EFFECTS_SIZE (4 * 0x120)
#define EU_SLOT_STATE 0x43a8     // {s32 state, s32}[slot]: 1 asked for, 2 made, 0 nothing pending
#define EU_HAS_BONUS 1ull        // in EU_FLAGS: the set bonus was worked out
#define QUIET_FRAMES 4           // nothing pending for this long: the clothes have landed
#define INSIST_FRAMES 120        // the game puts its piece back on this soon after a look: it does not take one there
#define ADD_UP_FRAMES 60         // the totals count as made after this long, also when the game was not seen making them

typedef struct { int32_t defense; uint8_t effects[EFFECTS_SIZE]; uint64_t bonus; } Totals;

static PlatMutex lock = PLAT_MUTEX_INIT;
static ArmorLook wish = {.dye = {-1, -1, -1}};
static int loaded;

static const char *file_path(void) {
    static char path[1024];
    snprintf(path, sizeof path, "%s/armor-look.txt", rt_config()->profile);
    return path;
}

// One line a part: <head|body|legs> <actor, or - for nothing> <dye>
static const char *const part_word[ARMOR_PARTS] = {"head", "body", "legs"};

static void load_locked(void) {
    if (loaded) return;
    loaded = 1;
    FILE *f = fopen(file_path(), "r");
    if (!f) return;
    char line[160], part[16], actor[ARMOR_ACTOR];
    int dye;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || sscanf(line, "%15s %63s %d", part, actor, &dye) != 3) continue;
        for (int p = 0; p < ARMOR_PARTS; p++)
            if (!strcmp(part, part_word[p])) {
                snprintf(wish.actor[p], ARMOR_ACTOR, "%s", actor);
                wish.dye[p] = dye;
            }
    }
    fclose(f);
}

static void store_locked(void) {
    FILE *f = fopen(file_path(), "w");
    if (!f) {
        rt_log("armor look: cannot write %s", file_path());
        return;
    }
    fprintf(f, "# Armor look: <head|body|legs> <actor shown, - for nothing> <dye, -1 undyed>\n");
    for (int p = 0; p < ARMOR_PARTS; p++)
        if (wish.actor[p][0]) fprintf(f, "%s %s %d\n", part_word[p], wish.actor[p], wish.dye[p]);
    fclose(f);
}

void armor_look_get(ArmorLook *out) {
    plat_mutex_lock(&lock);
    load_locked();
    *out = wish;
    plat_mutex_unlock(&lock);
}

void armor_look_set(int part, const char *actor, int dye) {
    if (part < 0 || part >= ARMOR_PARTS || !actor) return;
    plat_mutex_lock(&lock);
    load_locked();
    memset(wish.actor[part], 0, ARMOR_ACTOR);   // the looks are compared whole
    strncpy(wish.actor[part], actor, ARMOR_ACTOR - 1);
    wish.dye[part] = actor[0] ? dye : -1;
    store_locked();
    plat_mutex_unlock(&lock);
}

static int any(const ArmorLook *l) { return l->actor[0][0] || l->actor[1][0] || l->actor[2][0]; }

int armor_look_wanted(void) {
    if (!cfg_bool("TOTK_ARMOR_LOOK")) return 0;
    ArmorLook l;
    armor_look_get(&l);
    return any(&l);
}

int armor_look_command(const char *text) {
    char what[16], part[ARMOR_ACTOR], actor[ARMOR_ACTOR] = "";
    int dye = -1;
    const int n = sscanf(text, "%15s %63s %63s %d", what, part, actor, &dye);
    if (n >= 3 && !strcmp(what, "look")) {
        for (int p = 0; p < ARMOR_PARTS; p++)
            if (!strcmp(part, part_word[p])) return armor_look_set(p, strcmp(actor, "worn") ? actor : "", dye), 1;
    } else if (n == 2 && !strcmp(what, "delete")) {
        static ArmorPouch pouch;
        if (!armor_pouch_snapshot(&pouch)) return 0;
        int worn = 0, spare = 0;   // a copy Link does not wear, if there is one: a worn one is refused later
        for (int i = pouch.count - 1; i >= 0; i--) {
            if (strcmp(pouch.actor[i], part)) continue;
            const int on = pouch.entry[i] == pouch.worn_entry[0] || pouch.entry[i] == pouch.worn_entry[1] || pouch.entry[i] == pouch.worn_entry[2];
            *(on ? &worn : &spare) = pouch.entry[i] + 1;
        }
        if (spare || worn) return armor_pouch_delete((spare ? spare : worn) - 1, part), 1;
    }
    return 0;
}

static _Atomic int held;
int armor_look_held(void) { return atomic_load(&held); }

// ---- the main thread's, between frames. The two host calls read it while a frame runs, when nothing writes it.
static struct {
    uint64_t eu;
    ArmorLook shown;   // the looks that are on
    Totals own;        // what the game made of the clothes under them
    int quiet;         // frames without a pending slot
    int waited;        // frames since Link's own clothes were last touched
    int on_for;        // frames since the looks went on
} now_on;
// What the game last put on each part. Not known (when 0) for clothes that went on before the hook did.
static struct { char actor[ARMOR_ACTOR]; uint64_t dye, bare, flag; unsigned when; int insists; } own_piece[ARMOR_PARTS];
static unsigned puts_seen;
static _Atomic int dressed;        // the game put something on by itself
static _Atomic int added_up;       // the game added up since then
static _Thread_local enum { THE_GAME, A_LOOK, OWN_CLOTHES } caller;   // whose equip call it is

static _Atomic uint64_t *flags_of(uint64_t eu) { return (_Atomic uint64_t *)(uintptr_t)(eu + EU_FLAGS); }

static void totals_read(uint64_t eu, Totals *t) {
    t->defense = *(const int32_t *)(uintptr_t)(eu + EU_DEFENSE);
    memcpy(t->effects, (const void *)(uintptr_t)(eu + EU_EFFECTS), EFFECTS_SIZE);
    t->bonus = atomic_load(flags_of(eu)) & EU_HAS_BONUS;
}

static void totals_write(uint64_t eu, const Totals *t) {
    *(int32_t *)(uintptr_t)(eu + EU_DEFENSE) = t->defense;
    memcpy((void *)(uintptr_t)(eu + EU_EFFECTS), t->effects, EFFECTS_SIZE);
    if (t->bonus) atomic_fetch_or(flags_of(eu), EU_HAS_BONUS);
    else atomic_fetch_and(flags_of(eu), ~EU_HAS_BONUS);
}

// The game added up the clothes of an EquipmentUser.
static void totals_made(uint64_t eu) {
    if (!eu || eu != now_on.eu) return;
    atomic_store(&added_up, 1);
    if (!any(&now_on.shown)) return;
    static int32_t told = -1;
    const int32_t counted = *(const int32_t *)(uintptr_t)(eu + EU_DEFENSE);
    if (counted != told) rt_log("armor look: the game counts defense %d with the look on; %d stays", counted, now_on.own.defense);
    told = counted;
    totals_write(eu, &now_on.own);
}

// The equip function was called: equip(EquipmentUser, slot, SafeString *actor, dye, bare, flag).
static void equip_seen(const uint64_t x[6]) {
    const uint32_t part = (uint32_t)x[1] - SLOT_HEAD;
    if (caller == A_LOOK || !x[0] || x[0] != now_on.eu || part >= ARMOR_PARTS) return;
    const char *actor = x[2] ? *(const char *const *)(uintptr_t)x[2] : NULL;
    if (caller == THE_GAME) {   // the same piece again soon after a look went over it
        const int same = actor && own_piece[part].when && !strcmp(own_piece[part].actor, actor);
        if (!same) own_piece[part].insists = 0;
        else if (now_on.shown.actor[part][0] && now_on.on_for < INSIST_FRAMES) own_piece[part].insists++;
    }
    snprintf(own_piece[part].actor, ARMOR_ACTOR, "%s", actor ? actor : "");
    own_piece[part].dye = x[3], own_piece[part].bare = x[4], own_piece[part].flag = x[5];
    own_piece[part].when = actor && *actor ? ++puts_seen : 0;
    atomic_store(&added_up, 0);
    if (caller == THE_GAME) atomic_store(&dressed, 1);
}

static int landed(uint64_t eu) {
    for (int p = 0; p < ARMOR_PARTS; p++)
        if (*(const int32_t *)(uintptr_t)(eu + EU_SLOT_STATE + 8 * (SLOT_HEAD + p))) return 0;
    return 1;
}

// Which of Link's own pieces is a costume, asked right after the call that put it on: the last one.
static void learn_own_costume(uint64_t eu) {
    int last = 0;
    if (!(atomic_load(flags_of(eu)) & EU_COSTUME)) return;
    for (int p = 1; p < ARMOR_PARTS; p++)
        if (own_piece[p].when > own_piece[last].when) last = p;
    if (own_piece[last].when) armor_preview_learn_costume(own_piece[last].actor);
}

static int keeps_own(int part) {
    return own_piece[part].when && (own_piece[part].insists >= 2 || armor_preview_is_costume(own_piece[part].actor));
}

static uint64_t equip(Cpu *c, const ArmorLookGame *g, int part, const char *actor, uint64_t dye, uint64_t bare, uint64_t flag) {
    static char name[ARMOR_ACTOR];
    static _Alignas(16) uint64_t text;   // a SafeString: a pointer to the text's pointer. Guest addresses are host addresses.
    snprintf(name, sizeof name, "%s", actor);
    text = (uint64_t)(uintptr_t)name;
    atomic_fetch_and(flags_of(g->eu), ~EU_COSTUME);
    return rt_call(c, g->equip, 6, g->eu, (uint64_t)(SLOT_HEAD + part), (uint64_t)(uintptr_t)&text, dye, bare, flag);
}

// Link's own clothes back on: read from the save where the game's call was not seen, head first (a costume there keeps
// the other two from being read), then the calls that were seen, oldest first.
static void take_off(Cpu *c, const ArmorLookGame *g) {
    const unsigned seen = puts_seen;
    int known[ARMOR_PARTS];
    for (int p = 0; p < ARMOR_PARTS; p++) known[p] = own_piece[p].when != 0;
    memset(now_on.shown.actor, 0, sizeof now_on.shown.actor);   // from here on the game's totals stand
    caller = OWN_CLOTHES;
    atomic_fetch_and(flags_of(g->eu), ~EU_COSTUME);
    for (int p = 0; p < ARMOR_PARTS; p++)
        if (!known[p]) rt_call(c, g->eu_reread, 2, g->eu, (uint64_t)(SLOT_HEAD + p));
    for (unsigned after = 0;;) {
        int next = -1;
        for (int p = 0; p < ARMOR_PARTS; p++)
            if (known[p] && own_piece[p].when > after && own_piece[p].when <= seen &&
                (next < 0 || own_piece[p].when < own_piece[next].when)) next = p;
        if (next < 0) break;
        after = own_piece[next].when;
        char actor[ARMOR_ACTOR];
        memcpy(actor, own_piece[next].actor, sizeof actor);
        equip(c, g, next, actor, own_piece[next].dye, own_piece[next].bare, own_piece[next].flag);
    }
    learn_own_costume(g->eu);
    caller = THE_GAME;
    atomic_store(&added_up, 0);
    now_on.quiet = now_on.waited = 0;
}

static void put_on(Cpu *c, const ArmorLookGame *g, const ArmorLook *want) {
    // what the game itself dresses an empty slot in
    static const char *const bare[ARMOR_PARTS] = {"Armor_999_Head", "Armor_Default_Upper", "Armor_Default_Lower"};
    totals_read(g->eu, &now_on.own);
    now_on.shown = *want, now_on.on_for = 0;
    caller = A_LOOK;
    for (int p = 0; p < ARMOR_PARTS; p++) {
        if (!want->actor[p][0] || keeps_own(p)) continue;
        const int none = !strcmp(want->actor[p], ARMOR_LOOK_BARE), dye = none ? -1 : want->dye[p];
        const char *actor = none ? bare[p] : want->actor[p];
        const uint64_t ok = equip(c, g, p, actor, (uint64_t)(uint32_t)dye, (uint64_t)none, 1);
        rt_log("armor look: %s shows %s (dye %d)%s", part_word[p], actor, dye, ok & 1 ? "" : ": refused by the game");
        if (atomic_load(flags_of(g->eu)) & EU_COSTUME) {   // it dresses all three parts: no other look goes over it
            armor_preview_learn_costume(actor);
            break;
        }
    }
    caller = THE_GAME;
}

void armor_look_step(Cpu *c, const ArmorLookGame *g) {
    static ArmorLook asked;   // the wish the shown looks were made from
    if (g->eu != now_on.eu) {
        // another Link, dressed by the game: a save was loaded, or none is any more
        memset(&now_on, 0, sizeof now_on);
        memset(own_piece, 0, sizeof own_piece);
        now_on.eu = g->eu;
        atomic_store(&dressed, 0);
        atomic_store(&added_up, 0);
        atomic_store(&held, 0);
    }
    if (!g->eu) return;
    ArmorLook want;
    armor_look_get(&want);
    if (!cfg_bool("TOTK_ARMOR_LOOK")) memset(want.actor, 0, sizeof want.actor);
    const int by_game = atomic_exchange(&dressed, 0);
    if (by_game) now_on.quiet = now_on.waited = 0, learn_own_costume(g->eu);
    now_on.on_for++;
    if (any(&now_on.shown) && (by_game || memcmp(&want, &asked, sizeof want))) {
        rt_log("armor look: %s", by_game ? "the game dressed Link; the look goes on again" : "off for another choice");
        take_off(c, g);
    }
    now_on.quiet = landed(g->eu) ? now_on.quiet + 1 : 0;
    now_on.waited++;
    if (!any(&now_on.shown) && any(&want) && now_on.quiet >= QUIET_FRAMES &&
        (atomic_load(&added_up) || now_on.waited >= ADD_UP_FRAMES)) {
        put_on(c, g, &want);
        asked = want;
    }
    atomic_store(&held, any(&now_on.shown));
}

#ifdef RT_PATCH_PAGE

int armor_look_available(void) {
    const int set = rt_patch_set("armor_look");
    return set >= 0 && !rt_patch_held_off(set) && (rt_game_version == 121 || rt_game_version == 143);
}

// The end of the adding up: ldr x8, [EquipmentUser, #0x18], with the EquipmentUser in x19 (1.4.3 x26)
static void host_totals(Cpu *c) {
    const uint64_t eu = c->x[rt_game_version == 143 ? 26 : 19];
    c->x[8] = LD64(eu + 0x18);   // the replaced instruction
    totals_made(eu);
}

// In the equip function, past its prologue, with the arguments still in x0..x5: mov x20, x0
static void host_equip(Cpu *c) {
    c->x[20] = c->x[0];   // the replaced instruction
    equip_seen(c->x);
}

__attribute__((constructor)) static void armor_look_register(void) {
    rt_register_host(RT_PATCH_PAGE + 0xda0, host_totals);
    rt_register_host(RT_PATCH_PAGE + 0xdb0, host_equip);
}

#else
int armor_look_available(void) { return 0; }
#endif
