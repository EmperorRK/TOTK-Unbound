// Hidden fuses (TOTK_FUSE_HIDE_WEAPON / TOTK_FUSE_HIDE_SHIELD, the Gear page): what is fused to the weapon or shield Link
// holds is not drawn, so the weapon or shield keeps its own look. Only the look changes: the fused thing stays where it
// is and does all it did.
//
// A horn can have several parts. Showing its entire actor after hiding it also shows the parts the game left out.
// Change only material visibility, remembering exactly which bits we changed. The same operation brings back the
// blade materials that the weapon hides when a horn takes their place. armor_sets.c host_frame runs this between
// frames on the game's main thread, for both the player and the inventory preview.
//
// The magic rods keep their fuse: the gem on a Magic Rod, Scepter or Staff is what makes it look like one.
#include "fuse_hide.h"

#include <string.h>

#include "cfg.h"
#include "cpu.h"
#include "garments.h"
#include "host.h"
#include "inv_cam.h"
#include "platform/platform.h"

enum {
    ACTOR_NAME = 0x218,
    ACTOR_PARTS = 0x228,        // its components, by fixed offsets
    PART_PIECE = 0x208,         // a weapon's, bow's or shield's own component
    PART_EQUIPMENT = 0x230,     // EquipmentUser: what an actor holds
    PART_RENDER = 8,
    COMP_OWNER = 0x18,
    EU_HELD = 0x20,             // links 0x18 bytes apart: 0 the weapon, 3 the bow, 4 the shield
    PIECE_FUSED = 0xb0,         // the link to what is fused to it
    LINK_DATA = 8, LINK_ID = 0x10,
    DATA_ACTOR = 0x40, DATA_ID = 0x48,
    MAX_UNITS = 16, MAX_MATERIALS = 128,
};

static const struct { int place; const char *key; } kinds[] = {{0, "TOTK_FUSE_HIDE_WEAPON"}, {4, "TOTK_FUSE_HIDE_SHIELD"}};

typedef struct { uint64_t data, actor; uint32_t id; } Ref;
typedef struct {
    uint64_t unit, bits;
    unsigned count;
    uint32_t mask[MAX_MATERIALS / 32], changed[MAX_MATERIALS / 32];
} Unit;
typedef struct {
    Ref ref;
    Unit units[MAX_UNITS];
} Appearance;
typedef struct { Appearance piece, fused; } Slot;
static Slot slots[2][sizeof kinds / sizeof *kinds];

static int read_ok(uint64_t a, void *out, size_t n) { return a && plat_mem_read(a, out, n); }
static uint64_t read_ptr(uint64_t a) {
    uint64_t p = 0;
    return read_ok(a, &p, 8) && p >= 0x100000000ull ? p : 0;
}

static uint64_t ref_actor(const Ref *r) {   // 0 once the actor is gone, also when another has its memory
    uint32_t id = 0;
    return r->id != ~0u && read_ok(r->data + DATA_ID, &id, 4) && id == r->id ? read_ptr(r->data + DATA_ACTOR) : 0;
}

static uint64_t linked(uint64_t link, Ref *r) {
    memset(r, 0, sizeof *r);
    r->data = read_ptr(link + LINK_DATA);
    if (!r->data || !read_ok(link + LINK_ID, &r->id, 4)) return 0;
    return r->actor = ref_actor(r);
}

static uint64_t part(uint64_t actor, int which) {   // 0 when it is not the actor's own
    uint64_t parts = actor ? read_ptr(actor + ACTOR_PARTS) : 0, p = parts ? read_ptr(parts + (uint64_t)which) : 0;
    return p && read_ptr(p + COMP_OWNER) == actor ? p : 0;
}

static int is_rod(uint64_t actor) {
    static const char *const rods[] = {"Weapon_Sword_161", "Weapon_Lsword_161", "Weapon_Spear_161"};
    char name[24] = "";
    if (!read_ok(read_ptr(actor + ACTOR_NAME), name, sizeof name - 1)) return 0;
    for (size_t i = 0; i < sizeof rods / sizeof *rods; i++)
        if (!strcmp(name, rods[i])) return 1;
    return 0;
}

// TOTK_FUSE_HIDE_LOG=1 (environment only): each change
static void trace(uint64_t actor, uint64_t piece, int on) {
    static int log = -1;
    if (log < 0) { const char *v = cfg_get("TOTK_FUSE_HIDE_LOG"); log = v && !strcmp(v, "1"); }
    if (!log) return;
    char a[40] = "", b[40] = "";
    read_ok(read_ptr(actor + ACTOR_NAME), a, sizeof a - 1), read_ok(piece ? read_ptr(piece + ACTOR_NAME) : 0, b, sizeof b - 1);
    rt_log("fuse hide: %s %s %s", a, on ? "shown again" : "hidden on", b);
}

enum Target { ATTACHMENT, BLADE };
enum Action { APPLY, RESTORE };

// The WeaponParam groups for one-handed swords, two-handed swords and spears use these same two materials.
// Resolve them once per model unit. An ordinary fuse can leave the blade visible in the first place.
static void material_mask(Cpu *c, Unit *u, uint64_t vt, enum Target target) {
    uint64_t name = read_ptr(vt + 0xd8);
    for (unsigned i = 0; i < u->count; i++) {
        if (target == BLADE) {
            char text[24] = "";
            if (!name || !read_ok(rt_call(c, name, 2, u->unit, (uint64_t)i), text, sizeof text - 1) ||
                (strcmp(text, "Mt_Blade_Hide") && strcmp(text, "Mt_Blade_Hide_Seal"))) continue;
        }
        u->mask[i / 32] |= 1u << (i % 32);
    }
}

// The model walk is the same as skeleton.c skel_bones. The material count, name and visibility setter are the
// model unit's virtuals at +0xc8, +0xd8 and +0x1c8. The setter (1.2.1 main+0x2a40e44, 1.4.3 main+0x284444c)
// also notifies the renderer when a bit changes. Only call it for a change, as the game does on unfusing.
static int materials(Cpu *c, Appearance *a, enum Target target, enum Action action) {
    uint64_t parts = read_ptr(a->ref.actor + ACTOR_PARTS);
    uint64_t component = read_ptr(parts + PART_RENDER);
    uint64_t model = read_ptr(component + 0x28);
    uint32_t n = 0;
    if (!model || !read_ok(model + 0x20, &n, 4) || n > MAX_UNITS) return 0;
    uint64_t list = read_ptr(model + 0x28);
    int changed = 0;
    for (unsigned j = 0; list && j < n; j++) {
        uint64_t unit = read_ptr(read_ptr(list + 8ull * j)), vt = read_ptr(unit);
        uint64_t bits = read_ptr(unit + (RT_V143 ? 0xe8 : 0x148));
        uint64_t set = read_ptr(vt + 0x1c8);
        uint16_t count = 0;
        if (!vt || !bits || !set || !read_ok(unit + (RT_V143 ? 0x10a : 0x16a), &count, 2) ||
            !count || count > MAX_MATERIALS) continue;
        Unit *u = &a->units[j];
        if (u->unit != unit || u->bits != bits || u->count != count) {
            if (action == RESTORE) continue;
            *u = (Unit){.unit = unit, .bits = bits, .count = count};
            material_mask(c, u, vt, target);
        }
        int show = action == APPLY ? target == BLADE : target == ATTACHMENT;
        for (unsigned word = 0; word * 32 < count; word++) {
            uint32_t mask = action == APPLY ? u->mask[word] : u->changed[word];
            uint32_t visible;
            if (!mask || !read_ok(bits + 4ull * word, &visible, 4)) continue;
            uint32_t change = mask & (show ? ~visible : visible);
            u->changed[word] |= change;
            while (change) {
                unsigned i = word * 32 + __builtin_ctz(change);
                rt_call(c, set, 3, unit, (uint64_t)i, (uint64_t)show);
                change &= change - 1;
                changed = 1;
            }
        }
    }
    return changed;
}

static int same_actor(Ref a, Ref b) {
    return a.actor == b.actor && a.id == b.id && a.data == b.data;
}

static Ref attachment(Ref piece) {
    Ref fused = {0};
    uint64_t p = part(piece.actor, PART_PIECE);
    if (p) linked(p + PIECE_FUSED, &fused);
    return fused;
}

static void restore_slot(Cpu *c, Slot *s, int weapon) {
    Ref piece = s->piece.ref, fused = s->fused.ref;
    if (ref_actor(&fused) == fused.actor && materials(c, &s->fused, ATTACHMENT, RESTORE)) trace(fused.actor, 0, 1);
    // After an unfuse the game wants the blade visible. Only undo our override if the same fuse is still attached.
    if (weapon && ref_actor(&piece) == piece.actor && same_actor(attachment(piece), fused))
        materials(c, &s->piece, BLADE, RESTORE);
    memset(s, 0, sizeof *s);
}

int fuse_hide_wanted(void) {
    for (size_t i = 0; i < sizeof kinds / sizeof *kinds; i++)
        if (cfg_bool(kinds[i].key)) return 1;
    return 0;
}

static _Atomic int holding;
int fuse_hide_held(void) { return holding; }

void fuse_hide_step(Cpu *c) {
    int want = fuse_hide_wanted();
    if (!want && !holding) return;
    uint64_t keep[19];   // rt_call can overwrite x0 through x18 before the main loop resumes
    memcpy(keep, c->x, sizeof keep);
    uint64_t who[2] = {want ? frame_player_actor() : 0, want ? inv_doll() : 0};
    int left = 0;
    for (int w = 0; w < 2; w++) {
        uint64_t gear = part(who[w], PART_EQUIPMENT);
        for (size_t k = 0; k < sizeof kinds / sizeof *kinds; k++) {
            Slot *s = &slots[w][k];
            Ref piece = {0}, fused = {0};
            int weapon = kinds[k].place == 0;
            if (gear && cfg_bool(kinds[k].key) && linked(gear + EU_HELD + 0x18 * (uint64_t)kinds[k].place, &piece) &&
                !is_rod(piece.actor)) fused = attachment(piece);
            if (s->fused.ref.actor && (!same_actor(s->piece.ref, piece) || !same_actor(s->fused.ref, fused)))
                restore_slot(c, s, weapon);
            if (!fused.actor) continue;
            s->fused.ref = fused;
            s->piece.ref = piece;
            if (materials(c, &s->fused, ATTACHMENT, APPLY)) trace(fused.actor, piece.actor, 0);
            if (weapon) materials(c, &s->piece, BLADE, APPLY);
            left = 1;
        }
    }
    holding = left;
    memcpy(c->x, keep, sizeof keep);
}
